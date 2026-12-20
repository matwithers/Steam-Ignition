# Releasing firmware

Users never build anything. GitHub Actions builds `firmware/c0m4t-ignition.factory.yaml`,
attaches it to a GitHub release, and publishes the install page and update manifest on
GitHub Pages. Boards check that manifest and Home Assistant offers the update.

This uses ESPHome's own reusable workflows (`esphome/workflows`), the same setup as the
official ESPHome project template.

## One-time setup

1. **Make the repository public.** The install page, the update manifest and the
   `external_components` / `dashboard_import` links all fetch from GitHub without a login.
   (GitHub Pages on a private repository also needs a paid plan, and boards still couldn't
   read it.)
2. **Settings > Pages > Build and deployment > Source: GitHub Actions.**
3. **Settings > Actions > General > Workflow permissions: Read and write.**

The pages end up at `https://matwithers.github.io/Steam-Ignition/`, and the manifest boards read is
`https://matwithers.github.io/Steam-Ignition/firmware/c0m4t-ignition.manifest.json`.
If the repository or owner name changes, update `update.source` in
`firmware/c0m4t-ignition.factory.yaml`, `dashboard_import` there, `external_components` in
`firmware/c0m4t-ignition.yaml`, and the links in the READMEs.

## Each release

1. Merge changes to `main`. **Release Drafter** opens or updates a draft release with a
   version like `27.1.0` (year.month.number), and **Build** compiles the firmware and attaches
   it to the draft.
2. Wait for **Build** to finish and the "DO NOT PUBLISH THIS RELEASE YET" notice to disappear
   from the draft.
3. Run **Actions > Release > Run workflow**. It publishes the draft, and **Publish Pages**
   updates the install page and manifest.
4. Within 6 hours every board shows a **Firmware** update in Home Assistant.

## Workflows

| File | What |
|---|---|
| `.github/workflows/release-drafter.yml` | Keeps a draft release with the next version and change log |
| `.github/workflows/build.yml` | Builds every `*.factory.yaml`; on pull requests it only checks the build |
| `.github/workflows/release.yml` | Publishes the draft |
| `.github/workflows/publish-pages.yml` | Publishes `static/` (install page) and the firmware files to GitHub Pages |

`esphome-version` in `build.yml` sets the ESPHome version releases are built with. Dependabot
keeps the `esphome/workflows` pin up to date.
