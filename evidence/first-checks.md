# First checks, entry 7

| Check | Result | Detail |
| --- | --- | --- |
| C1 io-hid module registers a FIDO device | running (l3-sol-a) | |
| C2 output reports reach the module | running (l3-sol-a) | |
| C3 software key answers INIT on the host | PASS, 2 Dec | Our own Python key (`probes/C3/softkey.py`): INIT nonce echoed, channel 0x00000001; PING 1,024 bytes over 18 packets. [C3.md](first-checks/C3.md) |
| C4 libfido2 and libcbor build with qcc | PASS, 2 Dec | libcbor v0.15.0 and libfido2 1.17.0 static (125,506 and 476,924 bytes); OpenSSL 3.0.22 and zlib from the SDP; 2 small patches (custom transport backend, QNX byte order and thread storage); test prints OK on the guest. [C4.md](first-checks/C4.md) |
| C5 image enforces security policies | PASS (fallback), 2 Dec | Fresh image: no policy (`policy id:0`). A test policy loaded at run time with no rebuild (`policy id:1f9`); a type denial is NOT tested yet. Abilities at spawn work: dropping the clock ability gives EPERM, the sibling sets the clock. [C5.md](first-checks/C5.md) | |
