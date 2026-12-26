# Releasing

Maul RHI follows Semantic Versioning with tags `vX.Y.Z`. Before 1.0.0 any release may change the API, the ABI and every data format. The driver interface (the SPI) is outside that promise in every version, 1.x included: a driver built outside the tree is built with the release it serves ([overview](../internals/overview.md#the-librarys-profile)).

## How a release happens

1. Pull requests merge to `main` with conventional commit titles (`feat`, `fix`, `perf` and the rest; see [AGENTS.md](../../AGENTS.md#pull-requests)).
2. release-please (`.github/workflows/release.yml`, configured by `release-please-config.json` and `.release-please-manifest.json`) keeps a draft release pull request open, titled `chore: release X.Y.Z`. It moves the version macros between the release-please markers in `include/maul-rhi/base.h` and writes a changelog entry from the commit titles.
3. Before merging it, rewrite its `CHANGELOG.md` entry in user language: what changed for someone using the library, grouped as Added, Changed, Fixed, Removed and Security. Leave out refactors, tests, CI and documentation. Name changes to the contract, the container format or the SPI and who they reach: programs, shader cooks, or drivers built outside the tree.
4. When the Metal driver, the conformance suite or the MSL cook (`tools/mrhi_msl.py`, `tools/spirv_loads.py`, `tools/shader_names.py`, `tools/shader_words.py`) changed since the last release, run the tests on a real Mac before merging it, on the commit being released: the `macos-clang-debug` preset with `-DMAUL_RHI_SEAM=OFF`, through the workspace's `tools/mac.sh`. CI cannot replace this run: its macOS runners have a paravirtual device without the timestamps and heaps the driver grants on real Macs. Without the run, the release waits.
5. Check that CI is green on `main`'s newest commit, which the merge adds only the notes and the version lines to: `gh run list --workflow ci.yml --branch main --commit <sha>`. The release pull request's own checks do not show it: the builds skip there, and `required` passes on skipped jobs.
6. Merge it. The release workflow tags the version, publishes the GitHub release with the same notes, and attaches the source archive, a `SHA256SUMS` file, an SPDX SBOM and a build provenance attestation.
7. When a release exists without its files (the assets job failed, or the release was made by hand because the release app could not make it), run the release workflow by hand from `main` with the release's tag, `gh workflow run release.yml --ref main -f tag=vX.Y.Z`. It builds the files from the commit the tag names when the run checks it, and attaches them. It refuses a name that is not `vX.Y.Z`, a tag other than the one release-please creates in the same run, a tag on a commit `main` does not hold, since the attestation names the workflow on `main`, and a release that already has files: it never replaces a published file. A run that failed after attaching some files is run again only once those files are deleted from the release by hand.

## Version bumps that go with a release

- **The ABI version** follows the library version by itself; nothing is bumped by hand.
- **The contract version** (`contract_version` in `contract/mrhi.json`, read by the tools and by no header): any change to `contract/mrhi.json` raises it: a type, a function, a doc comment, a refusal text or a mapping row, since every part reaches a reader through the headers, the API reference or the mapping tables ([contract.md](../internals/contract.md#versions)).
- **The SPI version** (`MRHI_SPI_VERSION` in `src/driver.h`) rises with any change to the interface the installed SPI headers declare (their types, macros and static inline functions, and the public types they reach), and with any change to what a driver must do or may assume without one: what a command record or a frame view means, the order the core hands them in, an answer it now expects or refuses. The handshake refuses a driver of another version, so a driver built against an older release is refused rather than misreading a frame. The mustpass list `conformance/mustpass/spi-<N>.txt` is renamed to it. It may rise in any release, a patch release too, since the SPI is outside Semantic Versioning's promise; name the change in the changelog for drivers built outside the tree. `tools/check_spi_version.py` refuses a pull request that changes what a driver's compiler sees without the rise; a change in meaning alone is raised by hand.
- **The container version** (5 for a container of free float math and 4 for any other: `CONTAINER_VERSION_MATH` and `CONTAINER_VERSION` in `src/container_table.c`, `VERSION_MATH` and `VERSION` in `tools/mrhi_container.py`) rises with any change to a container's bytes.

Each of these is part of the change that needs it, not of the release pull request.

## After a release

Libraries that fetch Maul RHI by tag move to the new tag in their own pull requests. Maul RHI's own seam check fetches Maul Window by tag (`test/seam/CMakeLists.txt`), and that tag moves by hand with each Maul Window release.
