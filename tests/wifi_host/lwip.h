#pragma once
#include <stdint.h>
#define WIFI_NETIF 1
struct netif_info { uint32_t ip; };
void lwip_get_netif_info(int, struct netif_info *);
