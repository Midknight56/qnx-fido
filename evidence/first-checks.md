# First checks, entry 7

| Check | Result | Detail |
| --- | --- | --- |
| C1 io-hid module registers a FIDO device | PASS, 2 Dec | All 3 load routes work (mount into the running server, a named second server, replace the default server). Client saw one collection, page 0xF1D0, and 3 input reports of 64 bytes. The module needs client attach and detach callbacks. The client needs root (`hidd_connect` gives "Permission denied (13)" to the plain user). [C1.md](first-checks/C1.md) |
| C2 output reports reach the module | PASS, 2 Dec | All 64 output bytes matched. No report ID item: the write callback gets ID 0, type 9. [C1.md](first-checks/C1.md) |
| C3 software key answers INIT on the host | PASS, 2 Dec | Our own Python key (`probes/C3/softkey.py`): INIT nonce echoed, channel 0x00000001; PING 1,024 bytes over 18 packets. [C3.md](first-checks/C3.md) |
| C4 libfido2 and libcbor build with qcc | PASS, 2 Dec | libcbor v0.15.0 and libfido2 1.17.0 static (125,506 and 476,924 bytes); OpenSSL 3.0.22 and zlib from the SDP; 2 small patches (custom transport backend, QNX byte order and thread storage); test prints OK on the guest. [C4.md](first-checks/C4.md) |
| C5 image enforces security policies | PASS (fallback), 2 Dec | Fresh image: no policy (`policy id:0`). A test policy loaded at run time with no rebuild (`policy id:1f9`); a type denial is NOT tested yet. Abilities at spawn work: dropping the clock ability gives EPERM, the sibling sets the clock. [C5.md](first-checks/C5.md) |
| C5b a policy type denies an action | PASS, 2 Dec | Locked type: `clock_settime refused (EPERM)`. Unlocked type: `clock_settime accepted`. The locked process cannot switch itself to the unlocked type: `secpol_transition_type refused (EPERM)`. So keygate can start the service tool in the unlocked type after the key check (decision 7, policy path). [C5b.md](first-checks/C5b.md) |
