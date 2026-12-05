# The control socket and ragtimectl

`ragtimectl` drives a running Ragtime from the shell: a script, a cron
job or an assistant can read the band and work the window without
screenshots or synthetic keystrokes. Every command does what the
window's own control for it does, on the GUI thread, and nothing more.

```
$ ragtimectl status
$ ragtimectl stations
$ ragtimectl send "@N0CALL GE OM, UR 599"
$ ragtimectl log 20
```

## The socket

- A Unix domain socket, never a TCP port: nothing on the LAN can reach
  it, so nothing on the LAN can key the rig through it.
- At `$XDG_RUNTIME_DIR/ragtime.sock`, else `~/.local/state/ragtime.sock`
  (the usual place on a Mac). The folder is made if it is missing.
- Made `0600`, and each connection's peer is checked to be the same
  user (`SO_PEERCRED` on Linux, `getpeereid` on macOS and the BSDs).
- `RAGTIME_CONTROL_SOCKET=0` turns it off; any other value is the path
  to use instead.
- Unix only. On Windows Ragtime starts no socket and says nothing.
- A socket left by a Ragtime that crashed is taken over. If another
  Ragtime still answers there, the second one starts without a socket
  and logs why.

## The wire

One command line in, one JSON object back, per connection. Every answer
has `"ok"`; a refusal has `"ok": false` and an `"error"` in words. The
listener hands the line to the GUI thread and waits up to 10 seconds for
its answer.

```
$ printf 'status\n' | nc -U "$XDG_RUNTIME_DIR/ragtime.sock"
{"ok":true,"call":"N0CALL","dial_hz":7110000,"band":"40m", ...}
```

## Commands

| Command | Does what |
| --- | --- |
| `status` | Dial and band, gear, path SNR, receive-only and why, pause, SWR trip, Auto ALC, group link, session, roll call readiness, the status note |
| `stations` | Stations heard, newest first: call, status, seconds since heard, SNR, locator, distance, takes sessions |
| `send TEXT` | Queues a chat line exactly as if typed in the entry line, `@CALL` addressing included. Refused with no host link; reports `held` when sending is paused or receive only |
| `rollcall` | Request roll call (or a check-in, when a roll call isn't due) |
| `pause on\|off` | Pause sending |
| `clear-trip` | Clears an SWR trip, as the menu does but without its dialog: the caller is the one who checked the antenna |
| `qsy MHZ` | Tunes the rig, as the dial does (`qsy 7.110`) |
| `autoalc on\|off` | The Auto ALC box |
| `gear [list\|auto\|NAME\|NUMBER]` | The gearshift: list the ladder, back to Auto, or pick a gear by short name, Data2G mode or number |
| `help` | The command list |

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
