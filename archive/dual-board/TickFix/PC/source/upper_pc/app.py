from __future__ import annotations

import os
import sys
from pathlib import Path


def _configure_qt_plugin_path() -> None:
    """Help frozen builds find Qt platform plugins."""
    if not getattr(sys, "frozen", False):
        return

    exe_dir = Path(sys.executable).resolve().parent
    bundle_dir = Path(getattr(sys, "_MEIPASS", exe_dir))
    candidates = [
        bundle_dir / "PySide6" / "plugins",
        exe_dir / "_internal" / "PySide6" / "plugins",
        exe_dir / "PySide6" / "plugins",
    ]

    for plugin_dir in candidates:
        platform_dir = plugin_dir / "platforms"
        if (platform_dir / "qwindows.dll").exists():
            os.environ["QT_PLUGIN_PATH"] = str(plugin_dir)
            os.environ["QT_QPA_PLATFORM_PLUGIN_PATH"] = str(platform_dir)
            return


_configure_qt_plugin_path()

from PySide6.QtGui import QFont
from PySide6.QtWidgets import QApplication

from .main_window import MainWindow


def main() -> int:
    app = QApplication(sys.argv)
    app.setApplicationName("Rock Sensor Upper PC")
    app.setFont(QFont("Microsoft YaHei UI", 9))
    window = MainWindow()
    if "--self-test" in sys.argv:
        window.centralWidget().setCurrentIndex(1)
        window.show()
        app.processEvents()
        ok = window.dual_page.isVisible() and not window.dual_page.start.isEnabled()
        window.close()
        return 0 if ok else 1
    window.show()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
