/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "session.h"
#include "../audit/audit.h"

#include <fcntl.h>
#include <inttypes.h>
#include <secpol/secpol.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define POLICY_FILE "/opt/keygate/etc/service.policy.bin"
#define VERIFIER "/opt/keygate/bin/keygate"
#define KEY_HEX_SIZE 64
#define VERIFY_LIMIT_MS 45000

struct service {
    pid_t pid;
    int input;
    int output;
};

static volatile sig_atomic_t stopping;

static void stop(int sig)
{
    (void)sig;
    stopping = 1;
}

static int spawn_child(secpol_file_t *policy, const char *type, char *const args[],
    int input, int output, int service, pid_t *pid)
{
    posix_spawnattr_t attrs;
    int error = posix_spawnattr_init(&attrs);
    if (error != 0)
        return error;
    posix_spawn_file_actions_t actions;
    error = posix_spawn_file_actions_init(&actions);
    if (error != 0) {
        posix_spawnattr_destroy(&attrs);
        return error;
    }

    uint32_t flags = POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK;
    sigset_t empty, defaults;
    sigemptyset(&empty);
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGPIPE);
    sigaddset(&defaults, SIGINT);
    sigaddset(&defaults, SIGTERM);
    sigaddset(&defaults, SIGHUP);
    error = posix_spawnattr_setsigdefault(&attrs, &defaults);
    if (error == 0)
        error = posix_spawnattr_setsigmask(&attrs, &empty);
    if (error == 0 && service) {
        flags |= POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETCRED;
        error = posix_spawnattr_setpgroup(&attrs, 0);
        if (error == 0)
            error = posix_spawnattr_setcred(&attrs, SERVICE_UID, SERVICE_GID);
    }
    if (error == 0)
        error = posix_spawnattr_setxflags(&attrs, flags);
    if (error == 0 && secpol_posix_spawnattr_settypeid(policy, &attrs, type, SECPOL_TYPE_NAME) != 0)
        error = errno ? errno : EINVAL;
    if (error == 0 && input >= 0)
        error = posix_spawn_file_actions_adddup2(&actions, input, STDIN_FILENO);
    if (error == 0 && input < 0)
        error = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    if (error == 0 && output >= 0)
        error = posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    if (error == 0 && output < 0)
        error = posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    if (error == 0 && !service)
        error = posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

    char *environment[] = {NULL};
    if (error == 0)
        error = posix_spawn(pid, args[0], &actions, &attrs, args, environment);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attrs);
    return error;
}

static int terminate(pid_t pid, int group)
{
    int killed = kill(group ? -pid : pid, SIGKILL);
    if (killed != 0 && errno != ESRCH)
        return -1;
    pid_t waited;
    do {
        waited = waitpid(pid, NULL, 0);
    } while (waited == -1 && errno == EINTR);
    return waited == pid ? 0 : -1;
}

static int wait_child(pid_t pid, int64_t deadline)
{
    while (!stopping) {
        int status;
        pid_t waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid)
            return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        if (waited == -1)
            return -1;
        int64_t now = now_ms();
        if (now < 0 || now >= deadline)
            break;
        struct timespec pause = {.tv_nsec = 10000000};
        nanosleep(&pause, NULL);
    }
    terminate(pid, 0);
    return -1;
}

static ssize_t receive(int fd, void *data, size_t size, int64_t deadline)
{
    size_t used = 0;
    struct pollfd source = {.fd = fd, .events = POLLIN};
    while (used < size) {
        if (stopping || poll_until(&source, 1, deadline) <= 0)
            return -1;
        ssize_t got = read(fd, (char *)data + used, size - used);
        if (got < 0)
            return -1;
        if (got == 0)
            break;
        used += (size_t)got;
    }
    return (ssize_t)used;
}

static int verify_key(secpol_file_t *policy, char key[KEY_HEX_SIZE + 1])
{
    const char prefix[] = "VERIFIED ";
    enum { LINE_SIZE = sizeof prefix - 1 + KEY_HEX_SIZE + 1 };
    char line[LINE_SIZE + 1];
    int64_t now = now_ms();
    int output[2];
    if (now < 0 || stopping || pipe2(output, O_CLOEXEC) != 0)
        return -1;
    int64_t deadline = now + VERIFY_LIMIT_MS;
    pid_t verifier;
    char *args[] = {VERIFIER, "verify", NULL};
    int error = spawn_child(policy, "svc_verifier", args, -1, output[1], 0, &verifier);
    close(output[1]);
    if (error != 0) {
        close(output[0]);
        return -1;
    }
    ssize_t length = receive(output[0], line, sizeof line, deadline);
    close(output[0]);
    if (length != LINE_SIZE) {
        terminate(verifier, 0);
        return -1;
    }
    if (wait_child(verifier, deadline) != 0 || memcmp(line, prefix, sizeof prefix - 1) != 0 ||
        line[LINE_SIZE - 1] != '\n')
        return -1;
    for (size_t i = sizeof prefix - 1; i < LINE_SIZE - 1; i++) {
        char c = line[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return -1;
    }
    memcpy(key, line + sizeof prefix - 1, KEY_HEX_SIZE);
    key[KEY_HEX_SIZE] = '\0';
    return 0;
}

static int start_service(secpol_file_t *policy, int64_t deadline, struct service *service)
{
    int input[2], output[2];
    if (pipe2(input, O_CLOEXEC) != 0)
        return -1;
    if (pipe2(output, O_CLOEXEC) != 0) {
        close(input[0]);
        close(input[1]);
        return -1;
    }
    char end[32];
    snprintf(end, sizeof end, "%" PRId64, deadline);
    char *args[] = {SERVICE_CLOCK, "serve", end, NULL};
    int error = spawn_child(policy, "svc_unlocked", args, input[0], output[1], 1, &service->pid);
    close(input[0]);
    close(output[1]);
    if (error != 0) {
        close(input[1]);
        close(output[0]);
        fprintf(stderr, "Start service tool: %s\n", strerror(error));
        return -1;
    }
    service->input = input[1];
    service->output = output[0];
    return 0;
}

static int end_service(struct service *service)
{
    close(service->input);
    close(service->output);
    int result = terminate(service->pid, 1);
    service->pid = 0;
    return result;
}

static int locked_clock(secpol_file_t *policy, int audit)
{
    int64_t now = now_ms();
    if (now < 0)
        return 2;
    char *args[] = {SERVICE_CLOCK, "locked", NULL};
    pid_t pid;
    int error = spawn_child(policy, "svc_locked", args, -1, -1, 1, &pid);
    if (error != 0) {
        fprintf(stderr, "Locked tool launch: %s\n", strerror(error));
        audit_record(audit, "none", "clock_write", "error");
        return 2;
    }
    int result = wait_child(pid, now + 3000);
    const char *event = result == 1 ? "refused_locked" : result == 0 ? "unexpected_allowed" : "error";
    if (audit_record(audit, "none", "clock_write", event) != 0 || result != 1)
        return 2;
    puts("CLOCK refused locked");
    return 1;
}

static int run_clock(struct service *service, int64_t deadline, int audit, const char *key)
{
    if (!deadline) {
        if (audit_record(audit, key, "clock_write", "refused_expired") != 0)
            return -1;
        puts("CLOCK refused expired");
        return 0;
    }

    char result;
    if (write(service->input, "C", 1) == 1 &&
        receive(service->output, &result, 1, deadline) == 1 && result == '0') {
        if (audit_record(audit, key, "clock_write", "allowed") != 0)
            return -1;
        puts("CLOCK allowed");
        return 0;
    }
    if (audit_record(audit, key, "clock_write", "error") != 0)
        return -1;
    puts("CLOCK refused service error");
    return -1;
}

static int command_loop(struct service *service, int64_t deadline, int audit, const char *key)
{
    char command[16];
    size_t used = 0;
    while (!stopping) {
        struct pollfd input[] = {
            {.fd = STDIN_FILENO, .events = POLLIN},
            {.fd = deadline ? service->output : -1, .events = POLLIN},
        };
        int ready = poll_until(input, 2, deadline);
        if (ready < 0)
            return stopping ? 0 : -1;
        int64_t now = now_ms();
        if (now < 0)
            return -1;
        if (deadline && now >= deadline) {
            int64_t woke = now_us();
            if (end_service(service) != 0)
                return -1;
            int64_t gone = now_us();
            if (audit_record(audit, key, "session", "expired") != 0)
                return -1;
            puts("SESSION expired");
            /* Microseconds from the deadline to the wake up and to the service tool being reaped. */
            if (woke >= 0 && gone >= 0)
                printf("SESSION expiry woke_us=%" PRId64 " gone_us=%" PRId64 "\n",
                    woke - deadline * 1000, gone - deadline * 1000);
            deadline = 0;
        } else if (input[1].revents) {
            return -1;
        }
        if (!input[0].revents)
            continue;
        char c;
        ssize_t got = read(STDIN_FILENO, &c, 1);
        if (got <= 0)
            return got == 0 || stopping ? 0 : -1;
        if (c != '\n') {
            if (used < sizeof command)
                command[used++] = c;
            continue;
        }
        if (used == 4 && memcmp(command, "quit", 4) == 0)
            return 0;
        if (used == 5 && memcmp(command, "clock", 5) == 0) {
            if (run_clock(service, deadline, audit, key) != 0)
                return -1;
        } else {
            puts("COMMAND refused");
        }
        used = 0;
    }
    return 0;
}

static int open_session(secpol_file_t *policy, int audit, long seconds)
{
    char key[KEY_HEX_SIZE + 1];
    if (verify_key(policy, key) != 0) {
        if (audit_record(audit, "none", "verification", "refused") != 0)
            return 2;
        puts("SESSION refused verification");
        return 1;
    }
    if (audit_record(audit, key, "verification", "allowed") != 0)
        return 2;

    int64_t now = now_ms();
    struct service service;
    if (now < 0 || stopping || start_service(policy, now + seconds * 1000, &service) != 0) {
        audit_record(audit, key, "session", "error");
        return 2;
    }
    int64_t deadline = now + seconds * 1000;
    int result = -1;
    pid_t worker;
    if (receive(service.output, &worker, sizeof worker, deadline) == (ssize_t)sizeof worker &&
        worker > 0 && worker != service.pid && audit_record(audit, key, "session", "opened") == 0) {
        printf("SESSION ready %ld %ld\n", (long)service.pid, (long)worker);
        result = command_loop(&service, deadline, audit, key);
    } else {
        fputs("Service tool readiness not received or saved\n", stderr);
    }
    if (service.pid) {
        if (end_service(&service) != 0)
            result = -1;
        if (audit_record(audit, key, "session", result == 0 ? "closed" : "error") != 0)
            result = -1;
    }
    return result == 0 ? 0 : 2;
}

int main(int argc, char **argv)
{
    long seconds = 0;
    if (argc == 3 && strcmp(argv[1], "open") == 0) {
        char *end;
        errno = 0;
        seconds = strtol(argv[2], &end, 10);
        if (errno || end == argv[2] || *end || seconds < 1 || seconds > MAX_SECONDS)
            return 2;
    } else if (argc != 2 || strcmp(argv[1], "locked") != 0) {
        fputs("Use session-launcher locked or session-launcher open SECONDS\n", stderr);
        return 2;
    }

    if (fcntl(STDIN_FILENO, F_GETFD) == -1 || fcntl(STDOUT_FILENO, F_GETFD) == -1 ||
        fcntl(STDERR_FILENO, F_GETFD) == -1)
        return 2;

    uint32_t id;
    if (getuid() != 0 || geteuid() != 0 || secpol_get_policy_id(&id) != 0 || id != SESSION_POLICY_ID) {
        fputs("Trusted launcher and loaded service policy required\n", stderr);
        return 2;
    }
    secpol_file_t *policy = secpol_open(POLICY_FILE, 0);
    if (!policy || secpol_type_id() != secpol_get_type_id(policy, "svc_launcher")) {
        fputs("Launcher type required\n", stderr);
        return 2;
    }
    int audit = audit_open();
    if (audit == -1) {
        perror("Open audit log");
        secpol_close(policy);
        return 2;
    }

    setvbuf(stdout, NULL, _IOLBF, 0);
    struct sigaction action = {.sa_handler = stop};
    sigemptyset(&action.sa_mask);
    int result = 2;
    if (signal(SIGPIPE, SIG_IGN) != SIG_ERR && sigaction(SIGTERM, &action, NULL) == 0 &&
        sigaction(SIGINT, &action, NULL) == 0 && sigaction(SIGHUP, &action, NULL) == 0)
        result = seconds ? open_session(policy, audit, seconds) : locked_clock(policy, audit);
    if (result == 2)
        fputs("Service session error\n", stderr);
    close(audit);
    secpol_close(policy);
    return result;
}
