# Papilio patch to espressif/usb_host_hid 1.0.0

Upstream `hid_host.c`, `get_interface_by_ep()` matches an interface by IN
endpoint address only. Endpoint addresses are unique per USB device, not per
bus, so two devices behind a hub (for example a keyboard and a gamepad, both
using endpoint 0x81) collide. The first input report from the second device
resolved to the first device's interface and tripped
`assert(get_hid_device_from_context(in_xfer) == iface->parent)` in
`in_xfer_done()`, rebooting the ESP32.

The patch also matches `iface->parent->dev_hdl` against the transfer's
`device_handle`. Diff against upstream: only `get_interface_by_ep()` and its
one caller in `in_xfer_done()`.

Remove this copy (and the `override_path` in `main/idf_component.yml`) once
upstream ships the same fix.
