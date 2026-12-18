# Yamcs lab for fdsd

Yamcs is the published image `yamcs/example-cfdp-udp:5.13.0`. `wslc` pulls it
and starts it with one configuration file mounted over the example. This lab
does not build an image.

The ground side is Yamcs entity 2. The spacecraft side is `fdsd` entity 1,
started in Fedora WSL. PDUs are raw CFDP over UDP. Entity ids are 2 octets
and sequence numbers are 4 octets, which is what this Yamcs example sends.
The checksum is the modular sum. Directory listing uses the Yamcs shape:
the listing bytes and the response travel on one transaction.

| Port | Where it is bound | Direction |
| --- | --- | --- |
| 8092 TCP | published to the host | Yamcs UI and HTTP API. Inside the container Yamcs still listens on 8090 |
| 40102 UDP | published on every host address | Yamcs receives PDUs here |
| 40103 UDP | Windows, started by `transfer.ps1` | `fdsd` sends PDUs here. The script forwards them to `127.0.0.1:40102` |
| 40101 UDP | host only, not published | Yamcs sends PDUs here. `fdsd` binds it |

40101 is left unpublished so the container cannot take the spacecraft port.
`fdsd` runs in Fedora WSL, so Yamcs is given that distro's address and sends
there. The Windows virtual Ethernet address is the gateway, and a PDU sent
there does not reach `fdsd`.

The return path is the other way around. A datagram from Fedora to the
published port does not enter the `wslc` proxy, while a datagram Windows
sends to `127.0.0.1:40102` does. `transfer.ps1` listens on UDP 40103 and
forwards each datagram to that localhost port. `fdsd` is told the peer is
the gateway on 40103.

## Start

From PowerShell, in this directory:

```text
.\start.ps1
.\transfer.ps1
```

`transfer.ps1` starts `fdsd` from `/tmp/fds-build` inside Fedora WSL. Pass
another build directory as the first argument when the binary lives elsewhere.
The build has to exist already. From the repository root, inside Fedora:

```text
cmake -S sw/fds -B /tmp/fds-build
cmake --build /tmp/fds-build --target fdsd
```

`transfer.ps1` then does four exchanges:

1. Class 1 upload of `class1.bin` from Yamcs into the fdsd filestore.
2. Class 2 upload of `class2.bin`.
3. A directory listing of the filestore root. `payload.bin` must appear.
4. A remote put. Yamcs asks entity 1 to send `payload.bin`, and the bytes
   land in the Yamcs `cfdpDown` bucket.

A passing run ends with `yamcs udp transfers passed`.

The UI is [http://localhost:8092](http://localhost:8092). Open the `cfdp`
instance. File transfer is the `cfdp0` service. Local entity `id2` is 2.
Remote entity `id1` is 1.

`run-fdsd.sh` can also be started by hand inside Fedora, with the build
directory and the peer address as arguments. The peer address is the Windows
host as seen from WSL, which is the default gateway. `127.0.0.1` inside WSL
does not reach a UDP port published by `wslc`. The filestore and the transfer
records are under `/tmp/opendelivery-yamcs`, on a Linux filesystem. A store
on the Windows mount cannot allocate the file Yamcs is sending.

## Stop

```text
.\stop.ps1
```

That stops and removes the container. The volume `opendelivery-yamcs-data`
keeps the archive. `wslc volume remove opendelivery-yamcs-data` drops it.
`transfer.ps1` stops the `fdsd` it started. A hand-started `fdsd` is stopped
with the pid in `run/fdsd.pid`.
