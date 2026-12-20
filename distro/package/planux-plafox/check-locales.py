"""Check the resources in the shipped omnijars, not just the staging directories."""

import sys
from pathlib import Path

from mozpack.mozjar import JarReader


def require(archive, name, *strings):
    content = archive[name].read().decode("utf-8")
    for string in strings:
        if string not in content:
            raise SystemExit(f"Missing {string!r} in {name}")


def check(root):
    toolkit = JarReader(file=root / "omni.ja")
    browser = JarReader(file=root / "browser/omni.ja")
    require(toolkit, "res/multilocale.txt", "en-US", "zh-CN")
    for locale in ("en-US", "zh-CN"):
        require(toolkit, "chrome/chrome.manifest", f"locale global {locale} ")
        require(browser, "chrome/chrome.manifest", f"locale branding {locale} ")
        require(browser, f"localization/{locale}/branding/brand.ftl", "-brand-full-name = Plafox")
        require(browser, f"localization/{locale}/browser/browser.ftl",
                "planux-window-enter-fullscreen-button", "planux-window-exit-fullscreen-button")
    require(browser, "localization/zh-CN/browser/browser.ftl", "进入全屏", "退出全屏")


if __name__ == "__main__":
    check(Path(sys.argv[1]))
