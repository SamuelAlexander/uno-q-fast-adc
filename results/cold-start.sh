#!/bin/bash
# Starts the sketch that is already in flash as after switching the power on, with no debugger.
# Run it in a terminal on the UNO Q. Nothing may be driving the pins: they float for about a second.
#
# OpenOCD puts the microcontroller into Shutdown mode, which cuts the power of its core, RAM and
# debug logic, and is then killed. A pulse on the reset pin ends Shutdown with a power-on reset
# (ST RM0456 Rev 7, page 437). "cannot read IDR" is the sign that the debug port has lost its power.
cd "$(mktemp -d)" || exit
/opt/openocd/bin/openocd -d1 -s /opt/openocd -s /opt/openocd/share/openocd/scripts -f openocd_gpiod.cfg -c '
gdb port disabled; tcl port disabled; telnet port disabled
reset_config srst_only srst_nogate srst_push_pull connect_assert_srst
init; reset halt; poll off
mmw 0x46020C94 0x4 0          ;# RCC_AHB3ENR: clock for PWR
mww 0x46020828 1              ;# PWR_DBPR: allow writes to the backup domain
mww 0x46020820 0              ;# PWR_BDCR1: backup RAM off, or Standby would be entered instead
mww 0x46020848 0xFF           ;# PWR_WUSCR: clear the wake-up flags
mmw 0x46020CF4 0x00800000 0   ;# RCC_CSR: clear the reset flags
mww 0x46020800 0x6            ;# PWR_CR1: Shutdown
mww 0xE000ED10 0x4            ;# SCR: deep sleep
mww 0x20000000 0xE7FEBF30     ;# in RAM: wfi, then a loop
echo "before Shutdown: RCC_CSR [mrw 0x46020CF4], DBGMCU_CR [mrw 0xE0044004]"
resume 0x20000000
sleep 50
if {[catch {mrw 0xE0044004}]} {echo "in Shutdown: no answer"} else {echo "STILL AWAKE"}
sleep 60000' > openocd.log 2>&1 &
pid=$!
for i in $(seq 200); do grep -qE 'no answer|AWAKE' openocd.log && break; sleep 0.1; done
kill -9 $pid; wait $pid 2>/dev/null
grep -E 'Shutdown|AWAKE|Error' openocd.log
sleep 1
gpioset -c gpiochip1 -t 100ms,0 38=0
echo "reset pin pulsed"
