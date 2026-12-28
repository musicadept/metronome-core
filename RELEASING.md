# Releasing

The frame lists of the offline benchmark are too large for the repository. They are
attached to every release as `metronome-core-beat-frames.tar.xz`, and
`bench/offline/results/archive.sha256` holds the checksum of that file.

1. **Fill in `CITATION.cff`.** Add `version`, `date-released` and `repository-code` (the
   address of this repository).
2. **Check.** CI must be green. Also run the CI workflow by hand with `full_bench` turned
   on. It repeats the full benchmark, compares the frame lists with
   `bench/offline/results/SHA256SUMS`, packs them, and uploads the archive as the build
   artifact `metronome-core-beat-frames`.
3. **Get the archive.** Use the one from the build artifact, or make it yourself:

   ```sh
   wasm/build.sh
   bench/offline/run.sh          # prints the run directory at the end
   python3 bench/offline/pack.py <run directory> metronome-core-beat-frames.tar.xz /tmp/SHA256SUMS
   diff /tmp/SHA256SUMS bench/offline/results/SHA256SUMS
   shasum -a 256 -c bench/offline/results/archive.sha256
   ```

   If the frame lists match but the checksum of the archive does not, another version of
   the xz library compressed it. Use the archive the checksum was made from, or commit
   the new checksum before tagging.
4. **Publish.** Tag the commit, create the release, and attach
   `metronome-core-beat-frames.tar.xz`.
5. **Check the download.** Fetch the file from the release page, not from your disk, into
   the root of a checkout of the tag:

   ```sh
   shasum -a 256 -c bench/offline/results/archive.sha256
   ```

   It must print `metronome-core-beat-frames.tar.xz: OK`. On Linux, `sha256sum -c` does
   the same.
