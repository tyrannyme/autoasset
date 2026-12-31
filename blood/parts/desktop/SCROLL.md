# Scroll input

Apply both Linux host patches as in tools/build, and link auto.desktop for
pinch support. A Wayland pointer frame now sends one scroll event with
horizontal motion in a and vertical motion in b. The raw host uses sixteenths
of a point, positive for content moving right or down. A physical wheel notch
is 120 points on Linux. A precise scroll ends with a separate zero-distance
event after both active axes stop. There is no synthesized momentum.

The Wayland pointer-gestures listener converts a cumulative pinch to
100 × ln(current scale / previous scale) points on the vertical axis.
Spreading fingers gives a positive amount. The modifiers are precise and
primary. On both Linux and Windows the UI host maps physical Ctrl to
primary (bit 0). Bit 3 is the Super key on those systems. X11 buttons 6 and
7 give positive and negative horizontal notches. Vertical buttons 4 and 5
are unchanged.

Run tools/test-scroll to exercise the actual staged Wayland callbacks,
including the event queue, with synthetic values. Run tools/hidden
tools/test-horizontal to deliver four buttons to an XWayland window in a
private KWin session. The protocol bindings in pointer-gestures.h and
pointer-gestures-code.h come from wayland-scanner 1.26.0 client-header
and private-code over wayland-protocols 1.50, unstable/pointer-gestures.
The generated files retain the upstream notice.
