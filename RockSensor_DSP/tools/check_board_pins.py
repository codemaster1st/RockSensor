"""Audit GPIO ownership, expected muxes, and optional pre-cleanup timing."""

import argparse
import re
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def code(text):
    return re.sub(r'/\*.*?\*/|//[^\n]*', '', text, flags=re.S)


def read(path):
    return code(path.read_text(encoding='utf-8-sig'))


def assignments(text, prefix):
    pattern = rf'({prefix}\.\w+\.bit\.\w+)\s*=\s*(\d+)\s*;'
    return dict((name, int(value)) for name, value in re.findall(pattern, text))


def check(condition, message):
    if not condition:
        raise SystemExit('FAIL: ' + message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline', type=Path, help='Pre-cleanup source ZIP')
    args = parser.parse_args()
    board = read(ROOT / 'src/bsp/board.c')
    expected = {pin: 0 for pin in (8, 10, 11, 47, 50, 51, 57, 81)}
    expected.update({18: 2, 19: 2, 54: 1, 55: 1, 56: 1})
    expected.update({pin: 3 for pin in (30, 31, 37, 38, *range(64, 80))})
    mux_writes = re.findall(r'GpioCtrlRegs\.GP[ABC]MUX[12]\.bit\.GPIO(\d+)\s*=\s*(\d+)', board)
    muxes = {int(pin): int(value) for pin, value in mux_writes}
    check(muxes == expected, f'Pin mux mismatch: {muxes}')
    check(len(mux_writes) == len(expected), 'Duplicate mux assignments')
    for register, pin, value in (
        ('GPBDIR', 50, 0), ('GPADIR', 10, 1), ('GPADIR', 11, 1),
        ('GPBDIR', 51, 1), ('GPBDIR', 57, 1), ('GPBDIR', 47, 1),
        ('GPADIR', 8, 1), ('GPCDIR', 81, 1), ('GPAQSEL2', 19, 3),
    ):
        check(assignments(board, 'GpioCtrlRegs').get(f'GpioCtrlRegs.{register}.bit.GPIO{pin}') == value,
              f'Incorrect direction/qualification for GPIO{pin}')
    for pin, port in ((47, 'B'), (81, 'C')):
        clear = board.index(f'GpioDataRegs.GP{port}CLEAR.bit.GPIO{pin} = 1;')
        direction = board.index(f'GpioCtrlRegs.GP{port}DIR.bit.GPIO{pin} = 1;')
        check(clear < direction, f'GPIO{pin} driver disabled too late')

    header = read(ROOT / 'src/bsp/board.h')
    for mode, register in (('TX', 'GPASET'), ('RX', 'GPACLEAR')):
        check(re.search(rf'#define\s+BOARD_RS485_{mode}\s+GpioDataRegs\.{register}\.bit\.GPIO8\b', header),
              f'RS485 {mode} must control GPIO8 on port A')
    check(board.index('BOARD_RS485_RX = 1;') < board.index('GpioCtrlRegs.GPADIR.bit.GPIO8 = 1;'),
          'U23 driver must be disabled before enabling GPIO8 output')

    sources = [p for p in ROOT.iterdir() if p.suffix.lower() in ('.c', '.h')]
    sources += list((ROOT / 'src').rglob('*.c')) + list((ROOT / 'src').rglob('*.h'))
    retired = r'\b(?:InitScibGpio|InitSpiaGpio|InitXintf16Gpio|InitXintf32Gpio|GPIO_setPinMuxConfig|Wait_LastOperation|init_zone6_zone7)\s*\('
    for path in sources:
        source = read(path)
        check(not re.search(retired, source), f'Retired entry point in {path}')
        check(not re.search(r'\bGPIO80\b', source), f'Retired RS485 pin GPIO80 in {path}')
        if path.parent != ROOT / 'src/bsp':
            check('GpioCtrlRegs' not in source and 'GpioDataRegs' not in source,
                  f'GPIO access outside BSP in {path}')
    project = ET.parse(ROOT / '.project')
    ET.parse(ROOT / '.cproject')
    check(not any(link.findtext('name') == 'DSP2833x_Spi.c'
                  for link in project.findall('.//link')), 'Legacy SPI source still linked')

    if args.baseline:
        with zipfile.ZipFile(args.baseline) as archive:
            original = code(archive.read('main.c').decode('utf-8-sig'))
            check(assignments(original, 'XintfRegs') == assignments(board, 'XintfRegs'),
                  'NAND bus timing changed')
            old_muxes = assignments(code(archive.read('DSP2833x_Xintf.c').decode('utf-8-sig')),
                                    'GpioCtrlRegs')
            for pin in (30, 31, 37, 38, *range(64, 80)):
                check(any(key.endswith(f'.GPIO{pin}') and 'MUX' in key and value == muxes[pin]
                          for key, value in old_muxes.items()), f'XINTF GPIO{pin} changed')
        print('PASS: NAND timing and retained XINTF muxes match the baseline')
    print(f'PASS: {len(expected)} configured GPIOs, including 2 parked RS485 direction outputs')
    print('PASS: GPIO ownership, mux uniqueness, direction, retired references, project XML')


if __name__ == '__main__':
    main()
