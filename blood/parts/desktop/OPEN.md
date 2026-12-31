# A second start

See demos/proofs/raise.blood. Call `auto.desktop.launch(id, absolute_file)`
once on the UI thread before creating a window. An empty file requests
activation alone. Resolve relative paths in the sender. Choose a stable ASCII
ID up to 64 letters, digits, periods, hyphens and underscores per profile.
Use the same ID only for windows that share a catalog. Keep CLI and MCP
commands outside the window path.

* Primary owns the inbox until exit and handles its own initial argument.
* Delivered means that the other instance accepted the request into its
  inbox. Exit without opening a second window. Loading may still fail there.
* Failed means the request could not be handed over. Report that to the
  caller. Avoid opening a second writer on the same profile.

Poll `auto.desktop.next_open(mut bytes)` with a 65536-byte buffer at each
event-loop tick, including while idle. Validate the path as for File > Open.
Call `auto.desktop.raise(window)` before consuming another launch. A window
can show “Opened filename” in its own status area on successful load.

On Wayland a local datagram carries the file and the launcher's
XDG_ACTIVATION_TOKEN. The receiver checks the sending UID. Requested means
the compositor received a request. Check `auto.desktop.focused(window)`
on a later frame. A missing token gives Unavailable unless already focused.
An expired or refused token may never produce focus. Do not synthesize
interaction. The command can say “Sent to the open window” and leave a
visible status there. The shell needs the kit's Wayland and X11 patches.
The activation bindings were generated with wayland-scanner client-header
and private-code from staging/xdg-activation/xdg-activation-v1.xml.

On Windows a message-only window receives bounded WM_COPYDATA. The sender
asks to let the receiver become foreground. Windows can refuse that permission.
The receiver restores a minimized window, tries SetForegroundWindow and asks
the taskbar to flash on refusal (Attention). Focused or a later focus check
is the positive signal. Never steal keyboard input to get around the policy.

[Results](../../evidence/raise.log) cover a private KWin desktop with a GTK
launcher and two files, and a separate Windows desktop with a minimized
window. The Windows desktop had no hardware focus. The restore and fallback
were observed there. The shell's actual taskbar and a foreground grant in
the user's session were not tested.
