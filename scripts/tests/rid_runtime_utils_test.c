#include "rid_runtime_utils.h"

#include <stdio.h>

static int require(int condition, const char *message)
{
    if (condition) return 0;
    fprintf(stderr, "[rid-runtime-test][fail] %s\n", message);
    return 1;
}

int main(void)
{
    if (require(rid_iface_name_valid("wlan0mon"),
                "normal interface was rejected") ||
        require(rid_iface_name_valid("wlx00:11.2-3"),
                "supported interface punctuation was rejected") ||
        require(!rid_iface_name_valid("wlan0;touch /tmp/injected"),
                "shell metacharacters were accepted") ||
        require(rid_hci_name_valid("hci0"), "normal HCI name was rejected") ||
        require(!rid_hci_name_valid("hci0;reboot"),
                "invalid HCI name was accepted") ||
        require(rid_udp_port_valid("39001"), "valid UDP port was rejected") ||
        require(!rid_udp_port_valid("0"), "zero UDP port was accepted") ||
        require(!rid_udp_port_valid("65536"), "oversize UDP port was accepted") ||
        require(!rid_udp_port_valid("39001x"),
                "partially numeric UDP port was accepted")) {
        return 1;
    }
    puts("[rid-runtime-test] PASS");
    return 0;
}
