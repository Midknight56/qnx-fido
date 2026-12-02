# Timed service access 0.1.0

The launcher runs one fixed service tool. The tool tries to write the current
wall clock value back to the clock. The locked type lacks this permission. The
unlocked type gets it after Keygate verifies the enrolled security key.

## Build and install

From the checkout in WSL, build into a directory outside the checkout.

```bash
source ~/qnx800/qnxsdp-env.sh
bash src/session/build.sh /tmp/keygate-session
bash src/keygate/build.sh /tmp/keygate-session/keygate
```

On the guest, install `session-launcher`, `service-clock` and `keygate` in
`/opt/keygate/bin`. Install `service.policy.bin` in `/opt/keygate/etc`.
Root owns all of these paths. Use mode `0755` for the `bin` and `etc`
directories and `service-clock`. Use mode `0700` for `session-launcher`,
`keygate` and `/opt/keygate/var`. Use mode `0444` for the policy file.
Reserve user and group ID `65534` for the service tool and its worker.

Install the key device and enroll a key using the verifier instructions.
The launcher uses the default credential store at `/etc/keygate`. Root is
trusted to install the policy, programs and credential store. Give the
technician access only to the fixed launcher command through the trusted
service entry point for your image. Keep the launcher and verifier binaries
and their parent directories writable only by root.

The build makes a mutable policy for this live test image. Plan the policy
with the rest of the image before deployment. The launcher checks the active
policy ID and its own type before it accepts requests. The unlocked tool uses
the locked type for its worker. [Policy types][types]

## Run on the guest

From a trusted root terminal with the key connected, load the policy and
try the locked action.

```sh
secpolpush /opt/keygate/etc/service.policy.bin
on -S /opt/keygate/etc/service.policy.bin -T svc_launcher /opt/keygate/bin/session-launcher locked
```

`CLOCK refused locked` means the policy refused the clock write. This
command exits `1`. Open a session and touch the enrolled key when required.

```sh
on -S /opt/keygate/etc/service.policy.bin -T svc_launcher /opt/keygate/bin/session-launcher open 20
```

The session limit can be 1 to 300 seconds. Type `clock` and press Enter
after `SESSION ready`. The successful reply is `CLOCK allowed`. The
launcher stops the tool and its worker when the timer expires. Type `clock`
again and the reply is `CLOCK refused expired`. Type `quit` to close the
launcher. Closing input also ends access. The deadlines use a monotonic
clock, a clock that ignores changes to the wall clock.

The verifier is a separate policy type. Its output stays private. Only a
successful exit and one complete line with the credential digest can open
the service. The launcher accepts no path or arbitrary service command from
the technician. See the audit folder for the log and page.

## T6

Run from the checkout in WSL against a disposable guest with the serial
link enabled. The test uses a software key and the real verifier. It checks
the locked clock and type transition, bad verifier output, active access,
expiry, child removal and the audit page. The loaded policy stays active
until the guest stops. Run T6 on its own guest or last on a shared test guest.

```bash
qvm up keygate-t6 --serial-link
bash src/session/t6.sh keygate-t6
qvm down keygate-t6
```

[types]: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/using_security_policy_types.html
