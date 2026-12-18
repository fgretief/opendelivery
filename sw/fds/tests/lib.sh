# SPDX-License-Identifier: Apache-2.0
# Shared helpers for the fdsd integration scripts.
# Callers are authorized by membership of group fds.

fds_prepare_group() {
	if ! getent group fds >/dev/null 2>&1; then
		sudo -n groupadd --system fds
	fi
	FDS_GID=$(getent group fds | awk -F: '{print $3}')
}

fdsctl() {
	if [ -z "${FDS_GID:-}" ]; then
		fds_prepare_group
	fi
	if id -G | tr ' ' '\n' | grep -qx "$FDS_GID"; then
		"$bin/fdsctl" "$@"
		return
	fi
	sudo -n setpriv --reuid="$(id -u)" --regid="$(id -g)" \
		--groups "$(id -g),$FDS_GID" --inh-caps=-all -- "$bin/fdsctl" "$@"
}
