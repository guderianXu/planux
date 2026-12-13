#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>

static int failure(GError *error)
{
    g_printerr("%s: %s\n", g_get_prgname(), error ? error->message : "operation failed");
    g_clear_error(&error);
    return 4;
}

static int open_uri(const char *argument)
{
    g_autoptr(GFile) file = g_file_new_for_commandline_arg(argument);
    g_autofree char *uri = g_file_get_uri(file);
    GError *error = NULL;
    if (!g_app_info_launch_default_for_uri(uri, NULL, &error)) return failure(error);
    return 0;
}

static int file_type(const char *argument)
{
    GError *error = NULL;
    g_autoptr(GFile) file = g_file_new_for_commandline_arg(argument);
    g_autoptr(GFileInfo) info = g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE,
        G_FILE_QUERY_INFO_NONE, NULL, &error);
    if (!info) return failure(error);
    const char *type = g_file_info_get_content_type(info);
    if (!type) return 4;
    puts(type);
    return 0;
}

static int default_app(const char *type)
{
    g_autoptr(GAppInfo) app = g_app_info_get_default_for_type(type, FALSE);
    if (app && g_app_info_get_id(app)) puts(g_app_info_get_id(app));
    return 0;
}

static int set_default(const char *desktop, char **types)
{
    g_autoptr(GDesktopAppInfo) app = g_desktop_app_info_new(desktop);
    if (!app) {
        g_printerr("xdg-mime: application not found: %s\n", desktop);
        return 2;
    }
    for (; *types; ++types) {
        GError *error = NULL;
        if (!g_app_info_set_as_default_for_type(G_APP_INFO(app), *types, &error))
            return failure(error);
    }
    return 0;
}

int main(int argc, char **argv)
{
    g_autofree char *name = g_path_get_basename(argv[0]);
    g_set_prgname(name);
    gboolean mime = strcmp(name, "xdg-mime") == 0;
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("%s (Planux GIO) 0.2\n", name);
        return 0;
    }
    gboolean help = argc == 2 && strcmp(argv[1], "--help") == 0;
    if (!mime && argc == 2 && argv[1][0] != '-') return open_uri(argv[1]);
    if (mime && argc == 4 && strcmp(argv[1], "query") == 0) {
        if (strcmp(argv[2], "filetype") == 0) return file_type(argv[3]);
        if (strcmp(argv[2], "default") == 0) return default_app(argv[3]);
    }
    if (mime && argc >= 4 && strcmp(argv[1], "default") == 0)
        return set_default(argv[2], argv + 3);
    fputs(mime ? "Usage: xdg-mime query filetype FILE | query default TYPE | default APP.desktop TYPE...\n"
               : "Usage: xdg-open FILE_OR_URL\n", help ? stdout : stderr);
    return help ? 0 : 1;
}
