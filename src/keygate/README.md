# Local key verification 0.1.0

Keygate enrolls one security key. It checks an answer from that key in the guest
before the service launcher grants access.

## Build and test

Run from the checkout in WSL. Package 7 E provides the library build.

```bash
source ~/qnx800/qnxsdp-env.sh
bash src/libfido2-qnx/build.sh
bash src/keygate/build.sh /tmp/keygate
bash src/keygate/t5.sh "$machine"
```

T5 uses a running guest with the serial link option. It installs the program
in a temporary test directory. The test drives the same command the technician
uses. It checks a good unlock, both a different key and a wrong signing key,
a prior answer, a repeated counter, missing touch and a refused file update.
It compares the saved record and the launcher test marker after each refusal.

## Guest commands

Install the executable at a path writable only by root. Connect the key at
`/dev/fido/0`. Run these commands as root.

```sh
mkdir -m 0700 /etc/keygate
/usr/sbin/keygate enroll
/usr/sbin/keygate verify
```

The key must support FIDO2, the ES256 signature algorithm, touch and a rising
signature counter. Enrollment requires a signed credential proof. An existing
credential blocks enrollment. Both commands accept a private store directory
as an optional final argument. The default is `/etc/keygate`.

The directory must belong to root with mode `0700`. The credential and
lock files belong to root with mode `0600`. The lock covers the entire read,
verification and update. An update writes and syncs a separate file first.
One rename replaces the old record. If a write stops before the rename, the
old record stays valid. The next attempt can clear the partial file.

## Handoff to the service launcher

Call the installed program by its absolute path with argument `verify`.
Use the default store. Check both its exit status and its complete standard
output. Grant access only on exit `0` with one line matching
`^VERIFIED [0-9a-f]{64}$`. The value is the SHA256 digest of the credential
ID in lowercase hex. The trusted launcher can use it as the audit identity.

Exit `1` is a refusal. A refusal leaves standard output empty and puts the
reason on standard error. Exit `2` means incorrect command usage. Exit `3`
means the program could not report an accepted result. An interrupted or failed
command grants no access. Enrollment returns `0` on success with no output.

Each attempt uses a new random challenge. The library checks the signature
against the stored public key and checks the relying party ID and touch.
Keygate compares the signed counter with the last stored value. It reports
success after saving the new value. The service launcher owns the session and
its expiry. [Signature verification](https://developers.yubico.com/libfido2/Manuals/fido_assert_verify.html)
