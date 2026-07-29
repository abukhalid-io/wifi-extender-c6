#pragma once

/*
 * Status heartbeat on the XIAO ESP32-C6's onboard USER LED (GPIO15, active-low).
 *
 * Blinks a slow heartbeat while everything is fine (setup mode, or router mode
 * connected to the home WiFi), and switches to a fast blink whenever the
 * device is configured to use a home WiFi but currently can't reach it.
 *
 * Note: the XIAO ESP32-C6 also has a CHARGE_LED next to the RESET button, but
 * it is hardwired to the onboard battery-charge IC and is not GPIO-controllable,
 * so only the USER LED can be driven by firmware.
 */
void status_led_start(void);
