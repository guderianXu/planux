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
    require(toolkit, "moz-src/browser/components/tabbrowser/TabUnloader.sys.mjs",
            "getIdleTabForWindow", "unloadIdleTabForWindow", "setMemorySaverEnabled", "isKeptAwake",
            "getIdleTabsForWindow", "unloadIdleTabsForWindow", "setSiteKeepAwake",
            "testExactPermissionFromPrincipal")
    require(browser, "modules/BrowserGlue.sys.mjs", "PLANUX_APP_TRACE", "Plafox graphics",
            "browser.plafox.memorySaver.enabled", "browser.plafox.memorySaver.delayMs")
    for locale in ("en-US", "zh-CN"):
        require(toolkit, "chrome/chrome.manifest", f"locale global {locale} ")
        require(browser, "chrome/chrome.manifest", f"locale branding {locale} ")
        require(browser, f"localization/{locale}/branding/brand.ftl", "-brand-full-name = Plafox")
        require(browser, f"localization/{locale}/browser/browser.ftl",
                "planux-window-enter-fullscreen-button", "planux-window-exit-fullscreen-button",
                "plafox-application-menu =",
                "plafox-performance =", "plafox-graphics-active =", "plafox-sleep-tab =",
                "plafox-memory-saver =", "plafox-keep-awake =", "plafox-keep-site-awake =",
                "plafox-saver-delay =", "plafox-saver-minutes =",
                "plafox-sleep-batch =", "plafox-sleep-batch-count =",
                *(f"plafox-window-{name} =" for name in (
                    "menu", "minimize", "maximize", "restore", "exit-fullscreen",
                    "prev-tab", "next-tab", "duplicate-tab")))
    require(browser, "localization/zh-CN/browser/browser.ftl",
            "进入全屏", "退出全屏", "复制当前标签页", "上一个标签页", "下一个标签页")
    require(browser, "chrome/browser/content/browser/browser.xhtml",
            'id="plafox-window-popup"', 'id="plafox-performance-popup"',
            *(f'id="plafox-saver-{minutes}"' for minutes in (10, 30, 60)),
            'id="plafox-memory-saver"', 'id="plafox-keep-awake"', 'id="plafox-keep-site-awake"',
            'id="plafox-sleep-batch"')
    require(browser, "chrome/browser/content/browser/browser-menubar.js",
            "plafox-next-tab", "about:support#graphics", "about:unloads", "about:processes")


if __name__ == "__main__":
    check(Path(sys.argv[1]))
