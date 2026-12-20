"""Check the resources in the shipped omnijars, not just the staging directories."""

import sys
from pathlib import Path
from zipfile import ZipFile


def require(archive, name, *strings):
    content = archive.read(name).decode("utf-8")
    for string in strings:
        if string not in content:
            raise SystemExit(f"Missing {string!r} in {archive.filename}/{name}")


root = Path(sys.argv[1])
with ZipFile(root / "omni.ja") as toolkit, ZipFile(root / "browser/omni.ja") as browser:
    require(toolkit, "res/multilocale.txt", "en-US", "zh-CN")
    for locale in ("en-US", "zh-CN"):
        require(toolkit, "chrome/chrome.manifest", f"locale global {locale} ")
        require(browser, "chrome/chrome.manifest", f"locale branding {locale} ")
        require(browser, f"localization/{locale}/branding/brand.ftl", "-brand-full-name = Plafox")
        require(browser, f"localization/{locale}/browser/browser.ftl",
                "planux-window-enter-fullscreen-button", "planux-window-exit-fullscreen-button")
    require(browser, "localization/zh-CN/browser/browser.ftl", "进入全屏", "退出全屏")
