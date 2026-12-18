#pragma once
#include "generic/typedef.h"
#define WIFI_NETIF 1
struct netif_info { u32 ip, gw, netmask; };
void lwip_get_netif_info(u8, struct netif_info *);
