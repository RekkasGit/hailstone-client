"""Keep shared calendar buffers and platform-specific time calls out of client code."""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from check_core_names import C_EXT, strip_c  # noqa: E402


class LocalTimeTest(unittest.TestCase):
    def test_local_calendar_calls_stay_in_platform(self):
        call = re.compile(r"\b(?:localtime|ctime)(?:_[rs])?\s*\(")
        src = ROOT / "src"
        for path in src.rglob("*"):
            if path.suffix.lower() not in C_EXT or path.relative_to(src).parts[0] == "platform":
                continue
            text = path.read_text(encoding="utf-8")
            if "localtime" in text or "ctime" in text:
                match = call.search(strip_c(text))
                if match:
                    line = text.count("\n", 0, match.start()) + 1
                    self.fail(f"{path.relative_to(ROOT)}:{line} should use platform::local_time")
