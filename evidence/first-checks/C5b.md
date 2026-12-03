# C5b PASS. A policy type blocks a clock write on a running guest.

Both probes ran as root. They reused the C5 clock probe in `keep` mode. This mode leaves process permissions alone and tries to set the guest clock to the value it just read. The guest loaded both policies while running.

## Clock test

Run from the worktree root in PowerShell. The first policy grants both types the clock permission. The second policy grants it only to `svc_unlocked`.

```powershell
wsl.exe -d Ubuntu-24.04 -- bash -lc 'qvm up qnx-fido-g2-3 >/dev/null'
wsl.exe -d Ubuntu-24.04 -- bash -lc 'set -o pipefail; bash probes/C5b/run-clock.sh qnx-fido-g2-3 probes/C5b/baseline.policy 1291 2>&1 | tee probes/C5b/before.txt'
wsl.exe -d Ubuntu-24.04 -- bash -lc 'set -o pipefail; bash probes/C5b/run-clock.sh qnx-fido-g2-3 probes/C5b/service.policy 1292 2>&1 | tee probes/C5b/after.txt'
```

Before, exit 1. The baseline gave both types the clock permission. [Saved output](../../probes/C5b/before.txt)

```text
policy id:0
policy id:50b
svc_locked: keep: clock_settime accepted
FAIL svc_locked: expected exit 1 and "keep: clock_settime refused (EPERM)", got exit 0
svc_unlocked: keep: clock_settime accepted
```

After, exit 0. `EPERM` means permission denied. [Saved output](../../probes/C5b/after.txt)

```text
policy id:50b
policy id:50c
svc_locked: keep: clock_settime refused (EPERM)
svc_unlocked: keep: clock_settime accepted
PASS C5b clock policy
```

The first run used a link at `/proc/boot/secpol.bin`. When the second run tried to make the link again, the setup step returned `Permission denied`. The saved runner uses `on -S /tmp/c5b-policy.bin -T <type>` to read the same file that `secpolpush` loads. [Launch command reference](https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/o/on.html)

## Can the locked process change its own type?

No, under this policy. The probe checks its starting type and resolves the target type before it calls `secpol_transition_type()`. It checks its type again after the call. This policy gives `svc_locked` no right to set its type. Keygate should launch the service tool as `svc_unlocked` after it verifies the key. Give the launcher the right to select only the type it needs. [Type permissions reference](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/using_security_policy_types.html)

```powershell
wsl.exe -d Ubuntu-24.04 -- bash -lc 'set -e -o pipefail; source ~/qnx800/qnxsdp-env.sh; qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o /tmp/qnx-fido-g2-3-transition probes/C5b/transition.c -lsecpol; qvm put qnx-fido-g2-3 /tmp/qnx-fido-g2-3-transition probes/C5b/test-policy.sh /tmp; qvm sudo qnx-fido-g2-3 sh /tmp/test-policy.sh /tmp/qnx-fido-g2-3-transition /tmp/c5b-policy.bin transition 2>&1 | tee probes/C5b/transition.txt'
```

Exit 0 from the test. The probe returned 1 for the expected refusal. [Saved output](../../probes/C5b/transition.txt)

```text
transition: svc_locked to svc_unlocked: secpol_transition_type refused (EPERM), still svc_locked
PASS C5b transition guard
```

The clock check passed, so this run did not exercise the ability fallback. C5 records that check.

```powershell
wsl.exe -d Ubuntu-24.04 -- bash -lc 'qvm down qnx-fido-g2-3 && qvm list | grep qnx-fido-g2-3; rm -f -- /tmp/qnx-fido-g2-3-transition'
```

```text
qnx-fido-g2-3       inactive 22680
```
