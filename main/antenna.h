#pragma once

/*
 * RF antenna switch for the Seeed Studio XIAO ESP32-C6 board.
 *
 * The XIAO ESP32-C6 has both an on-board ceramic antenna AND a u.FL
 * connector for an external antenna, selected by an FM8625H RF switch:
 *   - GPIO3  = RF switch POWER. Must be driven LOW to activate switch control.
 *   - GPIO14 = RF switch SELECT. LOW = built-in ceramic antenna (default),
 *              HIGH = external u.FL antenna.
 *
 * Source: Seeed Studio Wiki, "Getting Started with Seeed Studio XIAO ESP32C6"
 * https://wiki.seeedstudio.com/xiao_esp32c6_getting_started/
 *
 * This call is only meaningful when building for the XIAO ESP32-C6 module.
 * It is safe/inert on a generic ESP32-C6 dev board without this RF switch
 * (the two GPIOs are simply driven low, which is their default/floating-safe
 * state on most boards).
 */
void antenna_select_internal(void);
