/*
 * DNS redirect server - used only during first-time setup so a phone
 * that joins the extender's setup AP automatically pops up the config page
 * (the "Sign in to network" captive portal prompt).
 *
 * Adapted from Espressif's official example:
 * https://github.com/espressif/esp-idf/tree/master/examples/protocols/http_server/captive_portal
 * (SPDX-License-Identifier: Unlicense OR CC0-1.0)
 */

#pragma once

#include "esp_netif.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef DNS_SERVER_MAX_ITEMS
#define DNS_SERVER_MAX_ITEMS 1
#endif

#define DNS_SERVER_CONFIG_SINGLE(queried_name, netif_key)  {        \
        .num_of_entries = 1,                                        \
        .item = { { .name = queried_name, .if_key = netif_key } }   \
        }

/**
 * @brief Definition of one DNS entry: NAME - IP (or the netif whose IP to answer)
 */
typedef struct dns_entry_pair {
    const char* name;       /**<! Exact match of the name field of the DNS query to answer, or "*" for all */
    const char* if_key;     /**<! Use this network interface IP to answer, only if NULL, use the static IP below */
    esp_ip4_addr_t ip;      /**<! Constant IP address to answer this query, if "if_key==NULL" */
} dns_entry_pair_t;

/**
 * @brief DNS server config struct defining the rules for answering DNS (A type) queries
 */
typedef struct dns_server_config {
    int num_of_entries;
    dns_entry_pair_t item[DNS_SERVER_MAX_ITEMS];
} dns_server_config_t;

/**
 * @brief DNS server handle
 */
typedef struct dns_server_handle *dns_server_handle_t;

/**
 * @brief Starts a simple DNS server that responds to all A queries with the
 * IP address of the given netif (used to force captive portal detection).
 */
dns_server_handle_t start_dns_server(dns_server_config_t *config);

/**
 * @brief Stops and destroys the DNS server's task and structs.
 */
void stop_dns_server(dns_server_handle_t handle);

#ifdef __cplusplus
}
#endif
