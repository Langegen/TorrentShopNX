# Port release versions and update notifications

Ports use their catalog topic and torrent identity for release tracking. A port's
NSP forwarder is only a launcher: its Title ID, NACP version and Nintendo update
number do not describe the installed port's release.

## What the UI reports

The Ports section and release details show the installed and catalog release
versions separately from the installation variant (language, mod or engine).

| Evidence for the same nonempty topic ID | Status |
| --- | --- |
| Identical canonical BTIH | Up to date, even if catalog version text changed |
| Confidently higher complete numeric release version | Update available |
| Different BTIH with equal, missing or unorderable version text | Release changed; review the release before installing |
| Confidently lower numeric catalog version | Catalog version is older; no update recommendation |
| No trustworthy installed baseline | Version unverified |
| Catalog unavailable, or topic missing | The corresponding unavailable/missing status |

Comparisons accept complete numeric versions such as `1.0.10` and common `v` /
`Version` prefixes. Dates, beta labels, suffixes and multiple bundled engine
versions are not ordered by their numeric prefix. Hexadecimal and base32 BTIH
encodings are normalized; changing trackers, display names or URI escaping does
not change release identity. Conflicting BTIH values are not accepted.

A changed torrent may affect another variant in the same release. It therefore
gets a separate **release changed** indication rather than a claim that the
installed engine is newer. Ports are excluded from the native NSP batch updater;
their update action opens the existing reviewed port installation flow.

## Installation and persistence

The download queue captures `port_release_version`, `port_release_hash` and
`port_variant_id` when the release is selected. These fields survive restart.
The worker saves `version` and `release_hash` in the installed port manifest only
after the existing post-install checks succeed. A captured version is attached
only if its torrent identity matches the installed release. If a remote backend
returns an opaque server ID, the validated magnet supplied to that same worker
provides the identity; a recognized actual BTIH takes precedence.

On update the installed variant ID is preselected. If it has disappeared, the
preview explains that a replacement must be reviewed. A restored queued download
resolves its saved ID against the rebuilt plan, so reordering the recipe cannot
silently change the choice. Missing or duplicate saved IDs stop that queued
installation instead of selecting a different variant by its old position.

Existing manifests remain readable. They have no historical release baseline,
so the application does not fill their installed version from the latest catalog
or a forwarder's metadata. A successful installation records the baseline for
future comparisons. Unregistered/manual ports likewise remain unverified.

Version detection does not write game files or start an automatic reinstall.
The existing installer's extraction, replacement and stale-file cleanup behavior
is unchanged; this feature does not provide save/configuration backup or rollback.

## Desktop regression checks

From the repository root, with a C++17 compiler available:

```sh
bash pctest/run_port_version_tests.sh
```

The new regression checks cover hash normalization, ordering and uncertain
versions, identity mismatch, metadata-only changes, legacy manifests, persisted
update state and stable variant lookup. The runner also checks existing native
version/status rules, port planner fixtures and library storage/uninstall behavior.
It uses temporary build/output paths and does not need the Switch SDK.

Desktop tests do not replace a Switch build or an on-console check of rendering,
installation, queue restoration and return-to-library refresh.
