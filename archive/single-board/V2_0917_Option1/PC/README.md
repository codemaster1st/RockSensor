# Rock Sensor Upper PC

Python upper-computer application for the F28335 RS485 waveform firmware in:

`C:\ti\c2000\C2000Ware_5_04_00_00\device_support\test\f2833x\f2833x\examples\spi_loopback_interrupts_test_V6.4`

## Install

```powershell
python -m venv venv
.\venv\Scripts\activate
pip install -r requirements.txt
```

## Run

```powershell
.\venv\Scripts\python.exe main.py
```

Or double-click `run_app.bat`.

Use the project interpreter below in PyCharm:

```text
D:\PycharmProjects\Rock_Sensor_1\venv\Scripts\python.exe
```

Do not use `D:\ProgramData\Anaconda3\python.exe` for this project. That
interpreter is Python 3.6 and cannot satisfy `PySide6>=6.6` or `numpy>=1.24`.

Default serial settings are `115200 8N1`. Commands have no line ending:

- `CAPTxxxxxxxx`: start 1000-point capture with an 8-digit hexadecimal
  post-save wait in milliseconds; the UI default and minimum are 100 ms
- `CAPS`: legacy start command with a fixed 1000 ms post-save wait
- `STOP`: stop capture
- `STAT`: query status
- `CLER`: clear NAND, with confirmation in the UI
- `PLAY`: start replay
- `PSTP`: stop replay

The application has three pages:

- Serial: connect the port, send capture/status/clear commands, and view firmware text.
- Data Download: send `PLAY/PSTP`, group received frames by `seg_idx + wave_id`, show live CH1-CH4 waveforms while downloading, choose a PC folder, and save selected segments as CSV files.
- Replay Data: select one or more downloaded segments and plot CH1-CH4 from the cached PC-side data.

The parser validates `A5 5A` binary waveform frames with CRC16-CCITT and decodes CH1-CH4 as signed 24-bit big-endian samples.
