# Thermistor logger

The thermistor reading doesn't match the reference thermometer. This sketch records the raw data we need to find out why and to fix it with a filter or a calibration model. It's set up for the heating test board (thermistor between 3V3 and A5, 10k from A5 to GND, heater on D6, 20 kHz PWM) and uses the same beta equation as `controller/Heating.cpp`, so `temp_c` is the reading the controller works with.

## Running it

1. Open `thermistor_logger.ino` in the Arduino IDE, select **Arduino Nano ESP32** and the port, and upload.
2. Measure the board's 3V3 pin with a multimeter. If it isn't 3300 mV, put the real value in `VSUPPLY_MV` and upload again.
3. Hold the thermistor between your fingers for a few seconds: `temp_c` should go up. If it goes down, the thermistor and resistor are the other way round from the test board, so set `NTC_ON_TOP` to `false`.
4. Record the output in one of two ways:
   - **Python (recommended):** close the Serial Monitor, then in PowerShell:
     ```powershell
     python -m pip install pyserial
     python log_thermistor.py COM5
     ```
     Use the port the Arduino IDE shows. You can type commands into the same window, and Ctrl+C saves the file.
   - **Serial Monitor only:** set it to 115200 baud, type commands there, and copy everything into a `.csv` file at the end.

The commands and every column are listed at the top of the sketch. The ones you'll use most:

| Command | What it does |
|---|---|
| `r 31.2` | records that the thermometer reads 31.2 °C |
| `h 30` | heater at a fixed 30 % (max 62.5 %, which is 30 W) |
| `s 30` | heater on/off around 30 °C, like the controller |
| `off` | heater off |
| `p 200` | one row every 200 ms |
| `quiet on` | pauses the heater while the ADC samples |

The heater switches off by itself above 40 °C or if the reading goes out of range.

## Runs to record

Keep the thermometer probe right next to the thermistor, and keep stirring the same in every run (on or off), since both change what each sensor sees. Type `r <reading>` every time you read the thermometer: those rows are what the model is fitted to.

1. **Noise.** Heater off, `p 100`, two minutes. Repeat with `h 30`, then with `h 30` and `quiet on`. If `mv_sd` and the spread of `temp_c` grow with the heater on and drop back with `quiet on`, the heater's switching is getting into the reading, and that needs a wiring or timing fix rather than a filter.
2. **Calibration (heater off).** With the heater running, the heater end of the container is warmer than the thermistor end, so the two sensors can disagree even when both are right. Keep the heater `off` and use water that is already at the temperature you want: room-temperature water, then kettle water mixed down to about 30 °C, then about 35 °C (in the container, or in a cup if the thermistor can be taken out). Stir, wait until both readings stop moving (a few minutes), then type `r <reading>` three or four times. Comparing `r_ohm` with `ref_c` lets us fit a better curve than the datasheet beta value.
3. **Step response.** Start at room temperature with `p 1000`. Run `h 30` for about 20 minutes, then `off` for about 20 minutes, typing `r <reading>` every minute. This shows how far the thermistor lags the water, which sets how much filtering we can afford.

Name each file after its run (for example `python log_thermistor.py COM5 noise_heater_on.csv`) and send the files back with a note of anything you changed, such as `VSUPPLY_MV`, where the probes were, and whether stirring was on.
