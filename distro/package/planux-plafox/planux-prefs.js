// Keep Plafox's controls visible in the borderless Sway session.
pref("browser.tabs.inTitlebar", 1);
pref("widget.gtk.rounded-bottom-corners.enabled", true);
pref("widget.gtk.global-menu.enabled", true);
pref("widget.gtk.global-menu.wayland.enabled", true);
// Follow GTK_USE_PORTAL in the Plaos session and GTK defaults elsewhere.
pref("widget.use-xdg-desktop-portal.file-picker", 2);
// The desktop may run under C.UTF-8. A user-selected language takes precedence.
pref("intl.locale.requested", "zh-CN,en-US");

// Limit spare processes on small machines, without capping active sites.
pref("dom.ipc.processPrelaunch.lowmem_mb", 8192);
pref("browser.tabs.unloadOnLowMemory", true);

// Open the local new tab page without a first-run promotion.
pref("browser.aboutwelcome.enabled", false);
pref("startup.homepage_welcome_url", "");
pref("startup.homepage_welcome_url.additional", "");
pref("datareporting.policy.firstRunURL", "");
pref("browser.shell.checkDefaultBrowser", false);
pref("browser.newtabpage.activity-stream.showSponsored", false);
pref("browser.newtabpage.activity-stream.showSponsoredTopSites", false);
pref("browser.newtabpage.activity-stream.feeds.section.topstories", false);
pref("browser.newtabpage.activity-stream.showWeather", false);
pref("browser.topsites.useRemoteSetting", false);
pref("browser.newtabpage.activity-stream.default.sites", "");
pref("browser.newtabpage.activity-stream.topSitesRows", 1);
pref("browser.urlbar.suggest.quicksuggest.sponsored", false);
