/* arctl: query ArcWM state or toggle effects for GameMode */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int
main(int argc, char *argv[])
{
	struct sockaddr_un addr = {.sun_family = AF_UNIX};
	const char *path = getenv("ARCWM_SOCKET");
	const char *dir = getenv("XDG_RUNTIME_DIR");
	const char *display = getenv("WAYLAND_DISPLAY");
	char msg[64], buf[4096];
	ssize_t n;
	int fd, len, mlen, failed = 0, first = 1;

	if (argc < 2 || argc > 3) {
		fprintf(stderr, "usage: arctl clients|outputs|ds|tearing|version|effects [on|off|reset|toggle|status]\n");
		return 2;
	}
	mlen = argc == 3
			? snprintf(msg, sizeof(msg), "%s %s", argv[1], argv[2])
			: snprintf(msg, sizeof(msg), "%s", argv[1]);
	if (mlen < 0 || mlen >= (int)sizeof(msg)) {
		fprintf(stderr, "arctl: command too long\n");
		return 2;
	}
	if (path)
		len = snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
	else if (dir && display)
		len = snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/arcwm-%s.sock",
				dir, display);
	else
		len = -1;
	if (len < 0 || len >= (int)sizeof(addr.sun_path)
			|| (fd = socket(AF_UNIX, SOCK_STREAM, 0)) < 0
			|| connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0
			|| write(fd, msg, (size_t)mlen) < 0) {
		fprintf(stderr, "arctl: cannot reach ArcWM (is it running?)\n");
		return 1;
	}
	while ((n = read(fd, buf, sizeof(buf))) > 0) {
		if (first)
			failed = n >= 8 && !strncmp(buf, "{\"error\"", 8);
		first = 0;
		fwrite(buf, 1, (size_t)n, stdout);
	}
	close(fd);
	return failed || first;
}
