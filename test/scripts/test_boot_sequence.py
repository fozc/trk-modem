"""Uretim baslangic yolundaki zorunlu init cagrilarini ve sirasini denetler.

Host testleri app_main() fonksiyonunu calistiramaz. C3 gecisinde
console_logger_init() cagrisi kaybolmus, kayitli log ayarlari acilista
yuklenmemis ve linker cslog/log komutlarini atmisti. Bu kontrol ayni
gerilemeyi kaynak duzeyinde yakalar.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
APP_MAIN = ROOT / "Application/app_main.c"


def app_main_calls():
    """app_main() govdesindeki yorumsuz satirlari sirayla dondurur."""
    text = APP_MAIN.read_text(encoding="utf-8")
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    start = text.index("void app_main(void)")
    body = text[start:]
    return [line.strip() for line in body.splitlines()
            if line.strip() and not line.strip().startswith("//")]


def position(lines, call):
    for index, line in enumerate(lines):
        if line.startswith(call):
            return index
    raise AssertionError(f"app_main() icinde '{call}' cagrisi yok")


class BootSequence(unittest.TestCase):
    def test_console_logger_is_initialized_after_settings_and_shell(self):
        lines = app_main_calls()
        settings = position(lines, "settings_init();")
        shell = position(lines, "shell_init(")
        logger = position(lines, "console_logger_init();")
        self.assertLess(settings, logger, "Log ayarlari SYSTEM yuklenmeden okunuyor")
        self.assertLess(shell, logger, "cslog/log komutlari shell hazir olmadan kaydediliyor")


if __name__ == "__main__":
    unittest.main()
