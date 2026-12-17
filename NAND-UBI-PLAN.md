# Plan: Harden NAND and UBI support

**Branch:** `wip-nand-support-2`
**Base:** `origin/main`
**Goal:** Make NAND and UBI installation reliable, safe, testable and ready for
merging into `main`.

The implementation should preserve the existing architecture, avoid unnecessary
dependencies and address the findings from the branch review in order of
priority.

## 1. Fix UBI device discovery and capacity calculation — P0

**Files:**
- `src/pu-ubi.c`
- `src/pu-ubi.h`
- `tests/mtd.c`
- `tests/meson.build`

**Tasks:**

- [x] Replace the incorrect sysfs attribute `mtd_dev` with `mtd_num`.
- [ ] ~~Replace the incorrect sysfs attribute `leb_size` with
      `eraseblock_size`.~~ Rejected: `leb_size` is the attribute defined by
      the Linux UBI sysfs ABI, `eraseblock_size` does not exist. Verified
      against `Documentation/ABI/stable/sysfs-class-ubi`, `leb_size` kept.
- [x] Verify all remaining sysfs attributes against the Linux UBI ABI.
- [x] Distinguish between an unattached UBI device and failed device discovery.
- [x] Propagate meaningful errors using `GError`.
- [x] Make sysfs discovery and capacity reading independently testable without
      accessing real devices.
- [x] Add regression tests using a temporary, simulated sysfs directory.

**Acceptance criteria:**

- [x] An attached UBI device is correctly identified by its MTD number.
- [x] Logical eraseblock size and available capacity are correctly retrieved.
- [x] Missing, malformed and inaccessible attributes are handled
      appropriately.
- [x] All tests run without root privileges.

## 2. Strengthen layout configuration validation — P1

**Files:**
- `src/pu-mtd.c`
- `src/pu-ubi.c`
- `src/pu-error.h`
- `tests/mtd.c`
- `tests/config/*.yaml`

**Tasks:**

- [x] Reject partitions combining `erase: false` with `ubi`.
- [x] Reject multiple inputs for volumes without a filesystem.
- [x] Reject duplicate volume names within the same UBI device.
- [x] Reject empty volume names.
- [x] Validate the maximum volume name length against the Linux UBI limit of
      127 bytes.
- [x] Reject invalid or non-positive fixed volume sizes.
- [x] Define consistent semantics for combining `size` and `expand`.
- [x] Reject prebuilt UBIFS images appearing after other volume inputs.
- [x] Add negative and positive configuration tests for each validation rule.
- [x] Ensure layouts that violate these rules fail before device initialization.
      Device-dependent capacity checks are covered in section 4.

**Configuration decisions:**

| Configuration | Behavior |
|---|---|
| `erase: false` with `ubi` | Reject |
| Multiple raw volume inputs | Reject |
| Duplicate volume names | Reject |
| `size` combined with `expand: true` | Reject |
| Prebuilt UBIFS image as first input | Allow |
| Prebuilt UBIFS image after other inputs | Reject |
| Files copied after a prebuilt UBIFS image | Allow |

**Risk:** Stricter validation may reject layouts previously accepted by the
development branch. Document these decisions explicitly.

## 3. Ensure reliable mount handling and cleanup — P1

**Files:**
- `src/pu-ubi.c`
- `src/pu-mount.c`
- `src/pu-mount.h`
- `src/pu-ubi.h`
- `tests/ubi.c`
- `tests/mount-root.c`
- `CHANGELOG.rst`

**Tasks:**

- [x] Stop using configuration-provided volume names directly as mount directory
      names.
- [x] Create unique mount directories underneath the existing mount prefix.
- [x] Introduce a common cleanup path for UBIFS operations.
- [x] Track whether a filesystem is currently mounted.
- [x] Attempt to unmount filesystems on every error path.
- [x] Remove temporary mount directories after successful unmounting.
- [x] Preserve the original error when cleanup also fails.
- [x] Avoid repeated mounting and unmounting between consecutive filesystem
      inputs where practical.
- [x] Add tests for cleanup following extraction, copying and verification
      failures.

**Acceptance criteria:**

- Failed installations do not unnecessarily leave mounted UBIFS volumes behind.
- Mount directory paths cannot be influenced through volume names.
- Installation retries do not require manual cleanup under normal failure
  conditions.

**Validation:** The unprivileged suite covers UBIFS failure handling with
simulated device operations. The mount-session tests using disposable ext4
images were built but not run; real UBIFS integration remains in section 9.

## 4. Improve volume allocation and size validation — P1

**Files:**
- `src/pu-ubi.c`
- `src/pu-ubi.h`
- `tests/mtd.c`
- `CHANGELOG.rst`

**Tasks:**

- [x] Preserve the existing LEB-based allocation algorithm.
- [x] Preserve fixed-volume reservation before calculating expanding volume
      sizes.
- [x] Validate raw input sizes against the final calculated volume capacity.
- [x] Validate prebuilt UBIFS image sizes against the final calculated volume
      capacity.
- [x] Perform capacity validation before creating any volumes.
- [x] Improve insufficient-capacity error messages to include volume names,
      required sizes and available capacity.
- [x] Extend allocation tests to cover boundary conditions and arithmetic
      overflow.

**Additional test cases:**

- [x] Exactly sufficient capacity.
- [x] No remaining capacity for expanding volumes.
- [x] Fewer remaining LEBs than expanding volumes.
- [x] Multiple fixed volumes requiring rounding.
- [x] Expanding volumes before and after fixed volumes.
- [x] Uneven division of remaining LEBs.
- [x] Oversized raw input on an expanding volume.
- [x] Oversized prebuilt UBIFS image.

**Validation:** The unprivileged tests exercise the same allocation and input
checks that run before the first volume is created on each UBI device.

**Risk:** Actual usable UBI capacity is only known after formatting and
attachment. Device-dependent validation cannot always occur before the original
partition contents are erased.

## 5. Improve input classification and UBIFS image handling — P2

**Files:**
- `src/pu-ubi.c`
- `src/pu-utils.c`
- `src/pu-utils.h`
- `tests/utils.c`
- `tests/ubi.c`
- `doc/layout-config-reference.rst`
- `CHANGELOG.rst`

**Tasks:**

- [x] Replace unanchored regular expressions used for input classification.
- [x] Classify inputs using their basename rather than their complete path.
- [x] Recognize supported archive extensions explicitly.
- [x] Recognize `.ubifs` images using an exact suffix match.
- [x] Introduce a shared classification helper where appropriate.
- [x] Skip `mkfs.ubifs` when the first input is a prebuilt UBIFS image.
- [x] Retain the initial writable mount of prebuilt UBIFS images.
- [x] Preserve ordinary file-copy and archive-extraction behavior.
- [x] Add regression tests for misleading filenames and directory names.

**Example classification matrix:**

| Input | Expected handling |
|---|---|
| `rootfs.tar` | Extract archive |
| `rootfs.tar.gz` | Extract archive |
| `rootfs.tar.xz` | Extract archive |
| `rootfs.ubifs` | Write filesystem image |
| `startup.sh` | Copy file |
| `target.bin` | Copy file |
| `/tmp/target/Image` | Copy file |
| `rootfs.ubifs.backup` | Copy file |

**Compatibility:** The classifier is shared by UBIFS layout parsing, capacity
validation and writing. eMMC input classification is unchanged.

## 6. Improve external command argument handling — P2

**Files:**
- `src/pu-ubi.c`
- `src/pu-utils.c`
- `src/pu-utils.h`
- `tests/utils.c`
- `CHANGELOG.rst`

**Tasks:**

- [x] Review all newly introduced external command invocations.
- [x] Ensure filenames, volume names and device paths are passed as individual
      arguments.
- [x] Prefer an argv-based spawning helper where practical.
- [x] Use argv for all reviewed commands; no shell quoting fallback is needed.
- [x] Preserve intentional argument splitting for `mkfs-extra-args`.
- [x] Return meaningful errors when commands fail.
- [x] Add tests covering whitespace, quotes and special characters in filenames.

**Commands to review:**

- `ubiformat`
- `ubiattach`
- `ubidetach`
- `ubimkvol`
- `ubiupdatevol`
- `mkfs.ubifs`
- `tar`

**Acceptance criteria:** Valid filenames containing spaces or quotation marks do
not alter command argument boundaries. Regression tests exercise the argv
helper and extraction with spaces, quotes, and special characters in local
filenames.

## 7. Improve memory ownership and code maintainability — P3

**Files:**
- `src/pu-mtd.c`
- `src/pu-ubi.c`
- `src/pu-ubi.h`
- `src/pu-flash.c`
- `src/pu-checksum.c`, `src/pu-checksum.h`
- `tests/mtd.c`, `tests/config/ubi-partial-parse.yaml`
- `tests/checksum.c`
- `CHANGELOG.rst`

**Tasks:**

- [x] Introduce `pu_mtd_input_free()`.
- [x] Introduce `pu_mtd_partition_free()`.
- [x] Use `G_DEFINE_AUTOPTR_CLEANUP_FUNC()` for partially constructed objects.
- [x] Free partially parsed volume lists on failure.
- [x] Release the `PuMtd` object when its constructor fails.
- [x] Replace manual list cleanup loops with `g_list_free_full()` where
      appropriate.
- [x] Review ownership of dynamically allocated filenames and paths.
- [x] Remove unnecessary allocations.
- [x] Reduce duplicated checksum verification logic where practical.
- [x] Keep the current separation between MTD and UBI modules.

**Scope restriction:** Avoid a major module restructuring or unrelated
refactoring. Introduce shared helpers only where they provide a clear benefit.

**Validation:** Unprivileged tests cover partial layout parsing and the shared
checksum helpers. A Valgrind run of the partial-parse test found no definite
leaks from the MTD or UBI code; existing leaks in the YAML configuration
parser remain outside this section.

## 8. Update documentation and release notes — P2

**Files:**
- `doc/layout-config-reference.rst`
- `doc/layout-config-examples.rst`
- `doc/data/layout-ubi-nand.yaml`
- `doc/usage.rst`
- `CHANGELOG.rst`

**Tasks:**

- [ ] Correct the documented UBI volume name length.
- [ ] Document volume name uniqueness requirements.
- [ ] Document the incompatibility between `erase: false` and `ubi`.
- [ ] Clarify `size` and `expand` semantics.
- [ ] Document raw volume input restrictions.
- [ ] Document prebuilt UBIFS image ordering restrictions.
- [ ] Explain UBIFS resizing limitations imposed by the image's maximum LEB
      count.
- [ ] Clarify when `mkfs-extra-args` applies.
- [ ] Correct the NAND example's mismatch between its partition size and
      comment.
- [ ] Distinguish raw MTD devices from block devices incorporating a flash
      translation layer.
- [ ] Document required runtime utilities and kernel prerequisites.
- [ ] Update the upcoming release's changelog for user-visible changes.
- [ ] Build the documentation with warnings treated as errors.

## 9. Introduce isolated UBI integration testing — P1

**Files:**
- `tests/ubi-root.c` — new
- `tests/meson.build`
- `tests/config/ubi-*.yaml`
- `.github/workflows/system-tests.yml` if suitable
- Additional isolated test infrastructure as required

**Tasks:**

- [ ] Evaluate `nandsim` and `mtdram` for integration testing.
- [ ] Select a disposable VM or dedicated isolated CI environment.
- [ ] Ensure tests cannot operate on physical MTD devices.
- [ ] Require explicit selection of the simulated test environment.
- [ ] Verify that the simulation supports the required MTD partition operations.
- [ ] Implement reliable setup and teardown.
- [ ] Add end-to-end installation tests.
- [ ] Integrate tests into CI only after confirming environment isolation.

**Integration test matrix:**

| Scenario | Expected result |
|---|---|
| Initial UBI installation | Successful formatting and attachment |
| Reinstallation | Existing UBI device detached correctly |
| Static volume | Raw content matches input |
| Dynamic raw volume | Raw content matches input |
| UBIFS archive | Extracted files match input |
| Prebuilt UBIFS image | Mountable filesystem |
| Empty UBIFS volume | Valid empty filesystem |
| Multiple expanding volumes | Correct equal LEB distribution |
| Mixed fixed and expanding volumes | Fixed capacity reserved correctly |
| Insufficient capacity | Controlled failure |
| Checksum mismatch | Controlled failure |
| Failed extraction | Filesystem cleanup performed |

**Safety requirement:** Never run these integration tests against physical
devices or automatically load NAND simulation modules on the development
machine. Obtain separate approval before executing privileged tests.

## 10. Build, test and validate

Run the user test suite after every source change.

**Configure the build if necessary:**

```sh
meson setup build --buildtype=debug
```

**Compile:**

```sh
meson compile -C build
```

**Run unprivileged tests:**

```sh
meson test --suite user -C build --print-errorlogs
```

**Build documentation:**

```sh
sphinx-build -W -b html doc build/doc/html
```

**Check changes:**

```sh
git diff --check
git diff --stat origin/main...HEAD
git status --short
```

**Run privileged tests only after separate safety approval:**

```sh
sudo meson test --suite root -C build --print-errorlogs
```

Optionally perform memory validation using existing sanitizer or Valgrind
tooling if available, without introducing mandatory dependencies.

## 11. Organize changes into logical commits

Keep each change independently buildable and testable. Include associated
regression tests with each behavioral fix.

Suggested commit sequence:

```text
src: ubi: Fix sysfs attributes for device discovery and capacity
src: ubi: Propagate errors during UBI device discovery
src: mtd: Reject UBI partitions with erase disabled
src: ubi: Validate volume names and input combinations
src: ubi: Ensure UBIFS mounts are cleaned up on failure
src: ubi: Validate input against calculated volume capacity
src: ubi: Improve input file type detection
src: ubi: Skip formatting before writing UBIFS images
src: ubi: Handle external command arguments safely
src: mtd: Improve partition and input memory ownership
tests: ubi: Add isolated UBI installation tests
doc: ubi: Clarify volume configuration and installation
CHANGELOG: Update NAND and UBI support release notes
```

Use signed-off commits and follow the existing repository conventions. Do not
rewrite pushed history, push changes or create release tags.

## Definition of done

- [x] Both blocking sysfs defects are resolved. (Only one existed:
      `mtd_dev` → `mtd_num`. The assumed `leb_size` defect is incorrect per
      the UBI sysfs ABI, see section 1.)
- [ ] Invalid layouts are rejected before destructive operations wherever
      possible.
- [ ] No configuration silently causes unintended erasure or input overwrites.
- [ ] Filesystem and mount resources are cleaned up on failure.
- [ ] Volume allocation is validated against actual device capacity.
- [ ] Raw and filesystem input handling is covered by regression tests.
- [ ] All unprivileged tests pass.
- [ ] Isolated UBI integration tests pass in an approved environment.
- [ ] Documentation builds without warnings.
- [ ] No new mandatory dependencies are introduced without approval.
- [ ] Changes are focused, reviewable and consistent with `AGENTS.md`.

**Recommended execution order:** Complete steps 1–4 first, followed by steps
5–9. Perform validation continuously throughout implementation.
