# The control socket and ragtimectl

`ragtimectl` drives a running Ragtime from the shell: a script, a cron
job or an assistant can read the band and work the window without
screenshots or synthetic keystrokes. It is the desk with a second way
in. A phone running Raggety sits at a desktop Ragtime through the same
desk (docs/ANDROID.md, "The desk"): every command here that does
something is a desk action, done on the GUI thread as the window's own
control does it, and every answer that reads the station is picked out
of the desk's snapshot. So ragtimectl and a seated phone always agree on
what a command means, and a new desk action reaches both.

```
$ ragtimectl status
$ ragtimectl stations
$ ragtimectl send "@N0CALL GE OM, UR 599"
$ ragtimectl log 20
```

## The socket

- Off until the operator turns it on, as the seat for phones is: tick
  "Let programs on this computer drive Ragtime (ragtimectl)" in
  Settings > Station, under Phones and ragtimectl.
- A Unix domain socket, never a TCP port: nothing on the LAN can reach
  it, so nothing on the LAN can key the rig through it.
- At `$XDG_RUNTIME_DIR/ragtime.sock`, else `~/.local/state/ragtime.sock`
  (the usual place on a Mac). The folder is made if it is missing.
- Made `0600`, and each connection's peer is checked to be the same
  user (`SO_PEERCRED` on Linux, `getpeereid` on macOS and the BSDs).
- `RAGTIME_CONTROL_SOCKET` overrides the box either way: `0` keeps it
  shut, `1` opens it at the default path, and any other value opens it
  at that path.
- Unix only. On Windows Ragtime starts no socket, and Settings has no
  box for it.
- A socket left by a Ragtime that crashed is taken over. If another
  Ragtime still answers there, the second one starts without a socket
  and says why in the status line.

## The wire

One command line in, one JSON object back, per connection. Every answer
has `"ok"`; a refusal has `"ok": false` and an `"error"` in words. The
listener hands the line to the GUI thread and waits up to 10 seconds for
its answer.

```
$ printf 'status\n' | nc -U "$XDG_RUNTIME_DIR/ragtime.sock"
{"ok":true,"ready":true,"ptt":false,"busy":false,"paused":false, ... ,"rig":{"dial":7110000,"band":"40 m", ...}}
```

## Commands

| Command | Desk | Does what |
| --- | --- | --- |
| `status` | snapshot | The host link (ready, transmitting, busy, the channel), Pause and 500 Hz, the ragchew, the gear (Auto, mode, speed, path S/N), and the rig: dial and band, receive only and why, SWR trip, last SWR, Auto ALC, TX level, the tuner and why it won't start |
| `stations` | snapshot | Stations heard, newest first: call, status, when heard, S/N, where |
| `snapshot` | snapshot | The whole snapshot a seated phone gets, chat and files included |
| `send TEXT` | `broadcast` | Queues a chat line exactly as if typed in the entry line, `@CALL` addressing included |
| `rollcall` | `checkin` | Request roll call (or a check-in, when a roll call can't go); queued while receive only |
| `pause on\|off` | `pause` | Pause sending |
| `narrow on\|off` | `narrow` | 500 Hz modes only |
| `clear-trip` | `clear-trip` | Clears an SWR trip, as the menu does but without its question: the caller is the one who checked the antenna |
| `tune` | `atu-tune` | Starts the rig's antenna tuner, as the Tune button does; refused while transmitting or tripped |
| `qsy MHZ` | `qsy` | Tunes the rig, as a pick on the dial does (`qsy 7.110`), with a QSY sent first when Settings > Station offers one |
| `autoalc on\|off` | `auto-alc` | The Auto ALC box |
| `gear [list\|auto\|NAME\|NUMBER]` | `gear`, `gear-auto` | The gearshift: list the ladder, back to Auto, or pick a gear by short name, Data2G mode or number |
| `desk NAME [VALUE]` | any | Any desk action by its own name, as a phone sends it (`desk call W1AW`, `desk leave`) |
| `help` | | The command list |

A refusal carries the desk's own reason, the same words a phone shows.

`ragtimectl log [N]` is the one command the socket doesn't answer: it
reads the last N Broadcast lines from the log on disk, so it works with
Ragtime closed. It looks where Ragtime keeps it (`~/.local/share/ragtime/`,
or `~/Library/Application Support/Ragtime/` on a Mac);
`RAGTIME_BROADCAST_LOG` points it elsewhere, for a Ragtime started with
its own config file.

`ragtimectl` (in `tools/ragtimectl/`, Python 3, standard library only)
prints a short summary; `--json` prints Ragtime's answer as it came.
Install it by putting it on your `PATH`, for example
`ln -s "$PWD/tools/ragtimectl/ragtimectl" ~/.local/bin/`.

## The control operator

The socket gives a script the same power as the keyboard, no more. The
operator who lets a script or an assistant call `send`, `rollcall`,
`qsy` or `clear-trip` is still the control operator for what goes out,
and an unattended program sending chat is automatic control, which the
rules for most HF data sub-bands do not allow. A safe pattern is to let
the program read freely (`status`, `stations`, `log`) and have a person
approve each exact line before it calls `send`. `pause on` is always
safe to call.
