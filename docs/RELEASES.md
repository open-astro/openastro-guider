# Releases

Ara Guider is released as a ready-made Debian package for arm64, Debian 13
Trixie. Every release is a tag `vX.Y.Z`, and the tag does the rest: the
[Release workflow](../.github/workflows/release.yml) builds the package, tests
it, publishes the GitHub Release and tells <https://apt.openastro.net> to pick
it up. There are no beta releases.

## Cut a release

1. Run `/release` in Claude Code, or do the same by hand on a branch
   `release/X.Y.Z`:
   - `version.md` holds the new version, a plain `X.Y.Z`.
   - `CHANGELOG.md`: `[Unreleased]` becomes `[X.Y.Z] - <date>`, with a new empty
     `[Unreleased]` above it.
   - `docs/releases/X.Y.Z.md` holds the release notes: short, in plain language,
     for the people who use the guider. This file is the text of the GitHub
     Release.
2. Push the branch and do a dry run. It builds, tests and installs the package,
   and publishes nothing:

   ```bash
   gh workflow run release.yml --ref release/X.Y.Z
   ```

3. Open the pull request and merge it.
4. Tag the merge commit and push the tag:

   ```bash
   git fetch origin
   git tag vX.Y.Z <merge commit>
   git push origin vX.Y.Z
   ```

5. Watch the run: `gh run list --workflow release.yml`.

A fix for an older version is tagged on its own branch, `stable/X.Y`. Every
other tag must be on `main`. The workflow refuses a tag that is anywhere else,
that does not match `version.md`, or that has no notes.

## What a release holds

| File | What it is |
|---|---|
| `openastro-guider_X.Y.Z_arm64.deb` | the package |
| `openastro-guider_X.Y.Z_arm64.deb.sha256` | its checksum |

The apt repository looks for these exact names. Do not change them.

## If something goes wrong

- **The build, a test or the install check fails:** nothing is published. If the
  failure was a hiccup, re-run the failed jobs. If the code needs a fix, merge
  it, delete the tag and tag the new merge commit.
- **The Release is there but apt does not have it:** the apt repository looks for
  new releases by itself, so it arrives within a few hours. Re-running the
  `Dispatch the apt release` job is quicker.
- **A bad version is out:** never replace its files. Release the next number.

## Setup, once

The last job starts the apt repository's release run as the
`open-astro-apt-release` GitHub App, the same one AlpacaBridge uses. This
repository needs the variable `APT_RELEASE_APP_CLIENT_ID` and the secret
`APT_RELEASE_APP_PRIVATE_KEY`. Without the variable the job is skipped.
