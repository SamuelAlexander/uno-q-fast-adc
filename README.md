# Fast analog reading on the Arduino UNO Q

Reads A0 and A1 at 67.5 kHz each, without gaps, in a single sketch.

![Plot of 40 ms of samples: a staircase on A0 and a flat line on A1](images/samples.png)

*40 ms of real samples from my board, 2,700 per pin. The board's own DAC plays a staircase on A0 and holds A1 steady.*

`analogRead()` sets the converter up again for every reading. A call takes 137.5 µs on my board, so two pins read in turn top out at 3.6 kHz each: too slow for most sound. This sketch lets the microcontroller's ADC run on its own: it scans both pins without pause, and the DMA controller stores every result in a ring buffer. Your code gets the samples in batches, and Serial shows the rate and the losses once a second:

```
611.0 s: 67567.8 Hz per channel, 0 dropped of 82567830 | A0 4102 (4098 to 4107) | A1 12350 (12344 to 12359)
```

After the drop count come the mean, lowest and highest reading of each pin in the last second, on a 14-bit scale (0 to 16383). "Dropped of" counts the samples of all pins together.

## Wiring

Connect your signals to A0 and A1, and their ground to GND.

**Keep them between 0 and 3.3 V.** The analog pins are not 5 V tolerant, and the absolute maximum is about 3.6 V ([UNO Q datasheet](https://docs.arduino.cc/resources/datasheets/ABX00162-ABX00173-datasheet.pdf), pages 21 and 30, version of 23 December 2026). Use a voltage divider for anything higher. A pin with nothing connected still shows a reading: mine sat near 5450.

## Run it

You need the Arduino UNO Q core (`arduino:zephyr`) 1.1.0 and the library Arduino_RouterBridge 0.4.4.

**Arduino IDE:** install the core in the Boards Manager and the library in the Library Manager. Then open `uno-q-fast-adc.ino`, select the UNO Q, upload, and open the Serial Monitor.

**Command line:** with the board on USB,

```
git clone https://github.com/SamuelAlexander/uno-q-fast-adc
cd uno-q-fast-adc
arduino-cli core update-index
arduino-cli lib update-index
arduino-cli core install arduino:zephyr@1.1.0
arduino-cli lib install Arduino_RouterBridge@0.4.4
arduino-cli compile -b arduino:zephyr:unoq .
arduino-cli board list
arduino-cli upload -b arduino:zephyr:unoq -p <port from the list> .
```

Then run `arduino-app-cli monitor` in a terminal on the board to see the output. In a script, keep its input open: with `ssh -n` or `</dev/null` it prints nothing, although the sketch runs.

**App Lab:** make a new app, paste the sketch over its `sketch.ino`, and run it. The readings are in the Serial Monitor tab. On my board the app was built with core 1.0.0, and the sketch runs there too. If core 1.1.0 was on the board before, the first try fails with `block write failed`: run the app again.

## Use the samples

Put your code in `process()`. It gets interleaved samples: `x[0]` is A0, `x[1]` is A1, `x[2]` is A0 again. Count the samples to get their time: pair `n` was taken `n / 67526` seconds after the start on my board (yours may differ slightly, see below). A1 is read 7.4 µs after A0, because both share the same converter.

`loop()` must come round again within 88 ms at this rate, with the time for `process()` included. That is half the ring: until then the DMA can't overwrite the batch you are working on. If `loop()` comes later, the waiting samples are thrown away and show up as dropped. While the capture runs, don't call `analogRead()`: A0 to A5 all use the same converter.

## Change the rate and the pins

The settings are at the top of the sketch. `PINS` takes one to six of A0 to A5, and the pins share the total rate:

    rate per pin = 40 MHz / (clocks of SAMPLE_TIME + 17) / 2^OVERSAMPLE / number of pins

| `PINS` | `OVERSAMPLE` | `SAMPLE_TIME` | Rate per pin | My run | Log in `results/` |
|---|---|---|---|---|---|
| A0, A1 | 3 | 3 | 67.5 kHz | 10 min, 0 dropped | `dac-10min.log` |
| A2, A3 | 3 | 3 | 67.5 kHz | 32 s, 0 dropped | `a2a3.log` |
| A0, A1 | 5 | 3 | 16.9 kHz | 32 s, 0 dropped | `low.log` |
| A0 to A5 | 3 | 3 | 22.5 kHz | 32 s, 0 dropped | `six.log` |
| A0, A1 | 0 | 3 | 540 kHz | 32 s, 0 dropped | `raw.log` |
| A0 | 0 | 0 | 1.8 MHz | 32 s, 0 dropped | `fast1.log` |

For a lower rate, raise `OVERSAMPLE`, up to 10: each sample then averages more conversions. In the fast rows half the ring fills sooner, so `loop()` has far less time: 11 ms at 540 kHz and 6 ms at 1.8 MHz.

## How I measured it

On 27 December 2026, on a UNO Q (4 GB) with core 1.1.0 and nothing wired to it. A0 and A1 are also the outputs of the chip's DAC, so the sketch can feed itself: with `DAC_TEST = true` it holds A0 at a quarter and A1 at three quarters of 3.3 V.

**Unplug everything from A0 and A1 before you set `DAC_TEST = true`.** The sketch then drives both pins.

I compiled with `arduino-cli` 1.4.1 and wrote each sketch with the board's own OpenOCD. That leaves the chip's debug clock on, which a normal start doesn't, so I then ran `results/cold-start.sh`: it cuts the power of the microcontroller's core and starts it again with a power-on reset and no debugger. The board itself stayed powered. Every log but `app-core100.log` and `power-on.log` started this way. I stamped each line with the board's Linux clock:

```
arduino-app-cli monitor | python3 -u -c 'import sys, time
for line in sys.stdin: print(f"{time.time():.3f}", line.rstrip(), flush=True)'
```

- **Rate:** 82,432,510 samples in 610.374 s by the Linux clock, which is 67,526 Hz per pin. The sketch prints 67,568 Hz because it uses the microcontroller's own clock, and that ran 0.06% slow on my board.
- **Drops:** 0 in that run. The sketch compares the samples it got with the number the converter must have made in the time, and starts counting once more than 8 are missing. The converter's own overrun flag, which it raises for a single lost result, never came up in any run.
- **Does the clock stop when the CPU sleeps?** The sketch counts time in CPU cycles, and the CPU sleeps in every `delay()`. The counter keeps going: after the same kind of start it matched a hardware timer to the cycle, in `delay()` and in sleep alone (`clock.log`, made with `clock-check/`).
- **After a real power-off:** I pulled the cable and plugged it back in. The sketch started by itself once Linux was up, and after 12 minutes it still had 0 dropped (`power-on.log`).
- **Order:** every A0 sample stayed between 4097 and 4110 and every A1 sample between 12343 and 12360, so the pins never swapped.
- **Does the drop counter work?** I added a 500 ms pause to `loop()` every 5 s. The first pause gave 67,921 dropped samples, as many as arrive in 503 ms, and the pins stayed in order (`stall.log`). Pauses of 80 ms lost nothing, and each pause of 100 ms showed up as dropped (`limit.log`).
- **A moving signal:** I made the DAC step A0 up and down once per `loop()`, about 450 times a second. The samples showed all 28,109 steps in 62 s and no wrong ones (`moving.log`, made with `moving-signal.diff`).
- **The picture:** `picture.log` holds its samples, made with `picture.diff`. The time of `analogRead()` is in `analogread.log`, made with `analogread/`.

## Limits

- **Why not 1 MHz per pin?** The converter manages 1.08 million conversions a second at this sample time. The sketch averages eight of them into each sample and shares them between two pins. Without the averaging you get 540 kHz per pin, and a single pin at the shortest sample time reaches 1.8 MHz.
- **You can't send it all to Linux.** Two pins make 270 kB/s, and the link between the two processors runs at 115,200 baud, about 11.5 kB/s. Filter, average or detect events in `process()`, and send the result.
- **The source must be strong enough.** The converter has 0.5 µs to charge from each pin, and 0.125 µs at `SAMPLE_TIME = 0`. A weak source reads wrong: my open A2 moved from 5455 to 6788 when A1 before it was at 12351. Raise `SAMPLE_TIME` or add an op-amp buffer.
- **The two pins are not simultaneous.** They are read in turn.
- **After power-on it waits for Linux.** The board starts the sketch only when Linux is up, so the first seconds are not captured.
- **Not tested:** a real sensor or signal generator, accuracy and noise, runs longer than 13 minutes, a second board, uploading from a computer (IDE or command line), and other libraries that use DMA. On core 1.0.0 I only ran it as an App Lab app, started with `arduino-app-cli`: 0 dropped after 35 s (`app-core100.log`).
- The sketch writes the ADC1 and GPDMA1 registers directly, so a later core could break it.

## License

[Apache-2.0](LICENSE)
