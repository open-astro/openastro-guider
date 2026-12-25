# Releases

Ara Guider is released as a ready-made Debian package for arm64, Debian 13
Trixie. The package is published on <https://apt.openastro.net> and nowhere
else: there is no GitHub Release to download it from.

Every release is a tag `vX.Y.Z`, and the tag does the rest. The
[Release workflow](../.github/workflows/release.yml) builds the package, runs its
tests, installs it on a clean Debian and starts it. When that passes it tells the
apt repository, which builds the package from the same tag, tries it again and
publishes it. There are no beta releases.

## Cut a release

1. Run `/release` in Claude Code, or do the same by hand on a branch
   `release/X.Y.Z`:
   - `version.md` holds the new version, a plain `X.Y.Z`.
   - `CHANGELOG.md`: `[Unreleased]` becomes `[X.Y.Z] - <date>`, with a new empty
     `[Unreleased]` above it.
   - `docs/releases/X.Y.Z.md` holds the release notes: short, in plain language,
     for the people who use the guider. They stay in the repository; the
     workflow refuses a tag without them.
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

When `main` already holds work for the next version, a fix for the newest release
is tagged on its own branch, `stable/X.Y`. Every other tag must be on `main`. The
workflow refuses a tag that is anywhere else, that does not match `version.md`, or
that has no notes.

**A fix for an older version is not published.** Apt takes only a version that is
newer than everything it has: once 3.2.0 is out, it ignores a tag `v3.1.1`, and no
run fails. Put the fix into the next version instead.

## What the apt repository looks for

It releases a tag only when all of this holds. Do not change one of these here
without changing it there (`build_debs.sh` in open-astro/apt-openastro-net):

- The tag is exactly `vX.Y.Z`, and `version.md` of that commit says `X.Y.Z`.
- The version is newer than every version of the guider that is on apt or was taken
  off it.
- The commit is on `main` or on `stable/X.Y`.
- The job called "Build the package and install it on a clean Debian" of the
  Release workflow passed for that tag and commit.
- `build-deb.sh --install-deps` and `build-deb.sh` build it on Debian Trixie and
  leave `../openastro-guider-X.Y.Z-arm64.deb`.

## If something goes wrong

- **The build, a test or the install check fails:** nothing is published. If the
  failure was a hiccup, re-run the failed jobs. If the code needs a fix, merge
  it, delete the tag and tag the new merge commit.
- **The run passed but apt does not have it:** the apt repository looks for new
  releases by itself, so it arrives within a few hours. Re-running the
  `Dispatch the apt release` job is quicker. If it still does not arrive, look at
  the runs of the apt repository.
- **A version that is on apt:** never move its tag. The apt repository publishes a
  version once and keeps that file, so the tag would no longer say what people
  run. Release the next number.

## Setup, once

The last job starts the apt repository's release run as the
`open-astro-apt-release` GitHub App, the same one AlpacaBridge uses. This
repository needs the variable `APT_RELEASE_APP_CLIENT_ID` and the secret
`APT_RELEASE_APP_PRIVATE_KEY`. Without the variable the job is skipped.
