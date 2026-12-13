#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdbool.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <wlr/types/wlr_damage_ring.h>
#include <wlr/types/wlr_scene.h>
#include "log.h"
#include "sway/lock.h"
#include "sway/output.h"
#include "sway/server.h"
#include "sway/tree/root.h"

#define SLEEP_SOCKET "/run/planux-session/sleep-lock.sock"

extern char **environ;
static int listener_fd = -1;
static int client_fd = -1;
static struct wl_event_source *listener_event;
static struct wl_event_source *client_event;
static bool acknowledged;

static void start_lock_client(void)
{
	pid_t pid;
	char *const arguments[] = { "/usr/bin/lock-session", NULL };
	if (posix_spawn(&pid, arguments[0], NULL, NULL, arguments, environ) != 0) {
		sway_log(SWAY_ERROR, "Could not start the Planux lock screen");
	}
}

static void close_client(void)
{
	if (client_event) {
		wl_event_source_remove(client_event);
		client_event = NULL;
	}
	if (client_fd >= 0) {
		close(client_fd);
		client_fd = -1;
	}
	acknowledged = false;
}

bool planux_sleep_lease_active(void)
{
	return acknowledged;
}

void planux_sleep_lease_check(void)
{
	if (client_fd < 0 || acknowledged || !planux_lock_outputs_presented()) {
		return;
	}
	if (send(client_fd, "L", 1, MSG_NOSIGNAL) == 1) {
		acknowledged = true;
	} else {
		close_client();
	}
}

static int finish_request(int fd, uint32_t mask, void *data)
{
	bool repaint = acknowledged;
	close_client();
	if (server.session_lock.lock && server.session_lock.lock->abandoned) {
		start_lock_client();
	} else if (repaint && server.session_lock.lock) {
		// A resumed display can need a fresh frame even if the lock UI's
		// contents and the scene damage have not otherwise changed.
		struct sway_output *output;
		wl_list_for_each(output, &root->all_outputs, link) {
			if (output->scene_output && output->wlr_output->enabled) {
				wlr_damage_ring_add_whole(&output->scene_output->damage_ring);
				wlr_output_schedule_frame(output->wlr_output);
			}
		}
	}
	return 0;
}

static int accept_request(int fd, uint32_t mask, void *data)
{
	int client = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
	if (client < 0) {
		return 0;
	}
	struct ucred credentials;
	socklen_t size = sizeof(credentials);
	if (client_fd >= 0 || getsockopt(client, SOL_SOCKET, SO_PEERCRED,
			&credentials, &size) < 0 || credentials.uid != 0) {
		close(client);
		return 0;
	}
	client_fd = client;
	client_event = wl_event_loop_add_fd(server.wl_event_loop, client,
		WL_EVENT_READABLE | WL_EVENT_HANGUP | WL_EVENT_ERROR, finish_request, NULL);
	if (!client_event) {
		close_client();
		return 0;
	}
	if (!server.session_lock.lock || server.session_lock.lock->abandoned) {
		start_lock_client();
	} else {
		planux_sleep_lease_check();
	}
	return 0;
}

void planux_sleep_lease_init(void)
{
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	if (!runtime || strcmp(runtime, "/run/planux-session") != 0) {
		return;
	}
	struct sockaddr_un address = { .sun_family = AF_UNIX, .sun_path = SLEEP_SOCKET };
	listener_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (listener_fd < 0) {
		return;
	}
	unlink(address.sun_path);
	if (bind(listener_fd, (struct sockaddr *)&address, sizeof(address)) == 0 &&
			listen(listener_fd, 4) == 0) {
		listener_event = wl_event_loop_add_fd(server.wl_event_loop, listener_fd,
			WL_EVENT_READABLE, accept_request, NULL);
	}
	if (!listener_event) {
		close(listener_fd);
		listener_fd = -1;
		unlink(address.sun_path);
		sway_log(SWAY_ERROR, "Could not create the Planux sleep socket");
	}
}

void planux_sleep_lease_finish(void)
{
	close_client();
	if (listener_event) {
		wl_event_source_remove(listener_event);
		close(listener_fd);
		unlink(SLEEP_SOCKET);
		listener_event = NULL;
		listener_fd = -1;
	}
}
