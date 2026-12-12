// SPDX-License-Identifier: MIT
/*
 * org.freedesktop.UPower.PowerProfiles for the Gemini, over cpu-profile, so a desktop's power
 * profile control (Noctalia's Power tab) can switch between the three profiles.
 *
 * Started by the first client that asks for the name, and idle between calls. The profile
 * in use is what cpu-profile recorded; the last one chosen here is applied again after a boot.
 * Who may set it is in the bus policy beside this file. The profile holds of
 * power-profiles-daemon (powerprofilesctl launch) are not offered.
 */
#include <errno.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#define NAME "org.freedesktop.UPower.PowerProfiles"
#define PATH "/org/freedesktop/UPower/PowerProfiles"
#define TOOL "/usr/lib/gemini/cpu-profile"
#define CURRENT "/run/gemini/cpu-profile"
#define SAVED "/var/lib/gemini/power-profile"

extern char **environ;

/* The bus's name for each profile, and cpu-profile's. */
static const struct {
	const char *bus, *tool;
} profiles[] = {
	{ "power-saver", "power-save" },
	{ "balanced", "balanced" },
	{ "performance", "performance" },
};
#define N_PROFILES (sizeof(profiles) / sizeof(profiles[0]))
#define BALANCED 1

/* The profile a file names, or -1. */
static int read_profile(const char *path)
{
	char line[64] = "";
	FILE *f = fopen(path, "re");

	if (!f)
		return -1;
	if (!fgets(line, sizeof(line), f))
		line[0] = '\0';
	fclose(f);
	line[strcspn(line, "\n")] = '\0';
	for (size_t i = 0; i < N_PROFILES; i++)
		if (!strcmp(line, profiles[i].tool))
			return i;
	return -1;
}

static int current(void)
{
	int i = read_profile(CURRENT);

	return i < 0 ? BALANCED : i;
}

static void save(int i)
{
	FILE *f;

	mkdir("/var/lib/gemini", 0755);
	f = fopen(SAVED ".new", "we");
	if (!f) {
		perror(SAVED);
		return;
	}
	fprintf(f, "%s\n", profiles[i].tool);
	if (fclose(f) || rename(SAVED ".new", SAVED))
		perror(SAVED);
}

/* cpu-profile's exit status: 0, 3 while the screen is off, anything else a failure. */
static int apply(int i)
{
	char *argv[] = { (char *)TOOL, (char *)profiles[i].tool, NULL };
	int status;
	pid_t pid;

	if (posix_spawn(&pid, TOOL, NULL, NULL, argv, environ))
		return -1;
	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			return -1;
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int get_active(sd_bus *bus, const char *path, const char *interface, const char *property,
		      sd_bus_message *reply, void *data, sd_bus_error *error)
{
	return sd_bus_message_append(reply, "s", profiles[current()].bus);
}

static int set_active(sd_bus *bus, const char *path, const char *interface, const char *property,
		      sd_bus_message *value, void *data, sd_bus_error *error)
{
	const char *wanted;
	int r = sd_bus_message_read(value, "s", &wanted);

	if (r < 0)
		return r;
	for (size_t i = 0; i < N_PROFILES; i++) {
		if (strcmp(wanted, profiles[i].bus))
			continue;
		r = apply(i);
		sd_bus_emit_properties_changed(bus, PATH, NAME, "ActiveProfile", NULL);
		if (r == 3)
			return sd_bus_error_set(error, SD_BUS_ERROR_FAILED, "The screen is off");
		if (r)
			return sd_bus_error_set(error, SD_BUS_ERROR_FAILED, "cpu-profile failed");
		save(i);
		return 0;
	}
	return sd_bus_error_setf(error, SD_BUS_ERROR_INVALID_ARGS, "No profile named %s", wanted);
}

static int get_empty(sd_bus *bus, const char *path, const char *interface, const char *property,
		     sd_bus_message *reply, void *data, sd_bus_error *error)
{
	return sd_bus_message_append(reply, "s", "");
}

static int get_profiles(sd_bus *bus, const char *path, const char *interface, const char *property,
			sd_bus_message *reply, void *data, sd_bus_error *error)
{
	int r = sd_bus_message_open_container(reply, 'a', "a{sv}");

	for (size_t i = 0; r >= 0 && i < N_PROFILES; i++)
		r = sd_bus_message_append(reply, "a{sv}", 2, "Profile", "s", profiles[i].bus,
					  "Driver", "s", "gemini");
	return r < 0 ? r : sd_bus_message_close_container(reply);
}

static const sd_bus_vtable vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_WRITABLE_PROPERTY("ActiveProfile", "s", get_active, set_active, 0,
				 SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE | SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_PROPERTY("PerformanceInhibited", "s", get_empty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("PerformanceDegraded", "s", get_empty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("Profiles", "aa{sv}", get_profiles, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_VTABLE_END
};

int main(void)
{
	sd_bus *bus = NULL;
	int r, saved = read_profile(SAVED);

	/* No profile set since the boot: put the last choice back. */
	if (saved >= 0 && saved != BALANCED && access(CURRENT, F_OK) && apply(saved))
		fprintf(stderr, "%s was not applied\n", profiles[saved].bus);

	r = sd_bus_open_system(&bus);
	if (r >= 0)
		r = sd_bus_add_object_vtable(bus, NULL, PATH, NAME, vtable, NULL);
	if (r >= 0)
		r = sd_bus_request_name(bus, NAME, 0);
	while (r >= 0) {
		r = sd_bus_process(bus, NULL);
		if (r == 0)
			r = sd_bus_wait(bus, UINT64_MAX);
	}
	fprintf(stderr, "bus: %s\n", strerror(-r));
	return 1;
}
