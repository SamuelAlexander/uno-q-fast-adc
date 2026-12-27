# Fast analog reading on the Arduino UNO Q

Reads A0 and A1 at 67.5 kHz each, without gaps, in a single sketch.

`analogRead()` sets the converter up again for every reading and is too slow for sound or vibration. This sketch lets the microcontroller's ADC run on its own: it scans both pins without pause, and the DMA controller stores every result in a ring buffer. Your code gets the samples in batches, and Serial shows the rate and the losses once a second:

```
610.0 s: 67567.8 Hz per channel, 0 dropped of 82432570 | A0 4102 (4098 to 4109) | A1 12351 (12344 to 12359)
```

After the drop count come the mean, lowest and highest reading of each pin in the last second, on a 14-bit scale (0 to 16383). "Dropped of" counts the samples of all pins together.

## Wiring

Connect your signals to A0 and A1, and their ground to GND.

**Keep them between 0 and 3.3 V.** The analog pins are not 5 V tolerant, and the absolute maximum is about 3.6 V ([UNO Q datasheet](https://docs.arduino.cc/resources/datasheets/ABX00162-ABX00173-datasheet.pdf), pages 21 and 30, version of 23 December 2026). Use a voltage divider for anything higher. A pin with nothing connected still shows a reading: mine sat near 5450.

## Run it

You need the Arduino UNO Q core (`arduino:zephyr`) 1.1.0 and the library Arduino_RouterBridge 0.4.4.

**Arduino IDE:** open `uno-q-fast-adc.ino`, select the UNO Q, upload, and open the Serial Monitor.

**Command line:** with the board on USB,

```
git clone https://github.com/SamuelAlexander/uno-q-fast-adc
cd uno-q-fast-adc
arduino-cli core install arduino:zephyr@1.1.0
arduino-cli lib install Arduino_RouterBridge@0.4.4
arduino-cli compile -b arduino:zephyr:unoq .
arduino-cli board list
arduino-cli upload -b arduino:zephyr:unoq -p <port from the list> .
```

Then run `arduino-app-cli monitor` in a terminal on the board to see the output.

**App Lab:** make a new app, paste the sketch over its `sketch.ino`, and run it.

## Use the samples

Put your code in `process()`. It gets interleaved samples: `x[0]` is A0, `x[1]` is A1, `x[2]` is A0 again. Count the samples to get their time: pair `n` was taken `n / 67526` seconds after the start on my board (yours may differ slightly, see below). A1 is read 7.4 µs after A0, because both share the same converter.

`loop()` must come round again within 130 ms at this rate, and `process()` has to finish in that time too. If not, the ring overflows and the lost samples show up as dropped. While the capture runs, don't call `analogRead()`: A0 to A5 all use the same converter.

## Change the rate and the pins

The settings are at the top of the sketch. `PINS` takes one to six of A0 to A5, and the pins share the total rate:

    rate per pin = 40 MHz / (clocks of SAMPLE_TIME + 17) / 2^OVERSAMPLE / number of pins

| `PINS` | `OVERSAMPLE` | `SAMPLE_TIME` | Rate per pin | My run | Log in `results/` |
|---|---|---|---|---|---|
| A0, A1 | 3 | 3 | 67.5 kHz | 10 min, 0 dropped | `dac-10min.log` |
| A2, A3 | 3 | 3 | 67.5 kHz | 31 s, 0 dropped | `a2a3.log` |
| A0, A1 | 5 | 3 | 16.9 kHz | 11 s, 0 dropped | `low.log` |
| A0 to A5 | 3 | 3 | 22.5 kHz | 31 s, 0 dropped | `six.log` |
| A0, A1 | 0 | 3 | 540 kHz | 31 s, 0 dropped | `raw.log` |
| A0 | 0 | 0 | 1.8 MHz | 31 s, 0 dropped | `fast1.log` |

For a lower rate, raise `OVERSAMPLE`: each sample then averages more conversions. In the fast rows the ring fills sooner, in 22 ms at 540 kHz and 13 ms at 1.8 MHz, so `loop()` has far less time.

## How I measured it

On 27 December 2026, on a UNO Q (4 GB) with core 1.1.0 and nothing wired to it. I compiled with `arduino-cli` 1.4.1 and wrote the sketch with the board's own OpenOCD. A0 and A1 are also the outputs of the chip's DAC, so the sketch can feed itself: with `DAC_TEST = true` it holds A0 at a quarter and A1 at three quarters of 3.3 V. I uploaded that and stamped each line with the board's Linux clock:

```
arduino-app-cli monitor | python3 -u -c 'import sys, time
for line in sys.stdin: print(f"{time.time():.3f}", line.rstrip(), flush=True)'
```

- **Rate:** 80,810,716 samples in 598.366 s by the Linux clock, which is 67,526 Hz per pin. The sketch prints 67,568 Hz because it uses the microcontroller's own clock, and that ran 0.06% slow on my board.
- **Drops:** 0 in that run. The sketch compares the samples it got with the number the converter must have made in the time, and starts counting once more than 8 are missing. The converter's own overrun flag, which it raises for a single lost result, never came up in any run.
- **Order:** every A0 sample stayed between 4097 and 4110 and every A1 sample between 12343 and 12359, so the pins never swapped.
- **Does the drop counter work?** I added a 500 ms pause to `loop()` every 5 s. The first pause gave 67,924 dropped samples, as many as arrive in 503 ms, and the pins stayed in order (`stall.log`).
- **A moving signal:** I made the DAC step A0 up and down once per `loop()`, about 450 times a second. The samples showed all 27,656 steps in 61 s and no wrong ones (`moving.log`, made with `moving-signal.diff`).

## Limits

- **Why not 1 MHz per pin?** The converter manages 1.08 million conversions a second at this sample time. The sketch averages eight of them into each sample and shares them between two pins. Without the averaging you get 540 kHz per pin, and a single pin at the shortest sample time reaches 1.8 MHz.
- **You can't send it all to Linux.** Two pins make 270 kB/s, and the link between the two processors runs at 115,200 baud, about 11.5 kB/s. Filter, average or detect events in `process()`, and send the result.
- **The source must be strong enough.** The converter has 0.5 µs to charge from each pin, and 0.125 µs at `SAMPLE_TIME = 0`. A weak source reads wrong: my open A2 moved from 5455 to 6790 when A1 before it was at 12351. Raise `SAMPLE_TIME` or add an op-amp buffer.
- **The two pins are not simultaneous.** They are read in turn.
- **Not tested:** a real sensor or signal generator, accuracy and noise, runs longer than 10 minutes, a second board, uploading from a computer (IDE or command line), and other libraries that use DMA. On core 1.0.0 I ran it as an App Lab app, started with `arduino-app-cli`: 0 dropped after 76 s (`app-core100.log`).
- The sketch writes the ADC1 and GPDMA1 registers directly, so a later core could break it.

## License

[Apache-2.0](LICENSE)
