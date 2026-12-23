# Branches and Publishing

- Verify remotes, base SHA, and working tree status before editing. Preserve `master`, reference paths, and shared history.
- Use recursive checkout (`git clone --recursive` or `git submodule update --init --recursive`) so official gitlinks under `external/` match their pinned commits.
- Keep commits descriptive and without co-authors. Keep binaries and build outputs out of Git.
- The coordinator integrates a verified revision. Publish only within the authorized scope and record both the remote SHA and the corresponding CI result.
