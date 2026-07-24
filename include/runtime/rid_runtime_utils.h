#ifndef RID_RUNTIME_UTILS_H
#define RID_RUNTIME_UTILS_H

#ifdef __cplusplus
extern "C" {
#endif

int rid_iface_name_valid(const char *iface);
int rid_hci_name_valid(const char *name);
int rid_udp_port_valid(const char *port);

#ifdef __cplusplus
}
#endif

#endif
