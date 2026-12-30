# Sketchbook

A sketchbook made just for Emilia. Working name: **Sketchbook** (kept in `src/app_name.h`).

This is a drawing app for a Samsung Galaxy Tab with S Pen, opened in Chrome and installed as a PWA from GitHub Pages.

Privacy: this app collects nothing, sends nothing, and keeps drawings on the device.

## Build

Native (needs SDL3):

```
make native
./build/native/sketchbook
./build/native/sketchbook --test
```

Web (needs Emscripten in `$EMSDK`, default `~/.local/share/emsdk`):

```
make web
python3 -m http.server 8377 --bind 127.0.0.1 --directory build/web/site
```

Then open `http://127.0.0.1:8377/` or `http://127.0.0.1:8377/?test`.

## Licences

- Program: MPL-2.0 (`LICENSE`)
- Future original educational content: CC BY-NC-SA 4.0 (`content/LICENSE`)
- Credit and commercial-use note: `NOTICE`
- Third-party notices shipped with the web build: `web/notices.txt`

## After the first merge

In the GitHub repository settings, set Pages source to **GitHub Actions**. The workflow builds on pull requests and deploys `main`.

## Claude Code review

Pull requests from this repository are reviewed by Claude Code via GitHub Actions (`.github/workflows/claude-code-review.yml`). A trusted `@claude` mention is handled by `.github/workflows/claude.yml`. Fork pull requests do not run these jobs, so the review secret is never exposed to forks.

The workflows need the repository secret `CLAUDE_CODE_OAUTH_TOKEN`. Until that secret exists, the review jobs fail to authenticate. The owner adds the secret; nothing else is required in the tree.

To turn review on:

1. Install the Claude GitHub App on this repository: https://github.com/apps/claude
2. Generate a token locally with `claude setup-token` and store it as the Actions secret `CLAUDE_CODE_OAUTH_TOKEN`.
3. Merge this setup to `main`. The action checks that the workflow file matches the default branch, so the first review of the setup pull request itself fails validation until that merge.

Reviews use `claude-sonnet-5-6` at `--effort medium`. Draft pull requests do not get a posted review; mark the pull request ready for review first. After the first review, a later push may skip; comment `@claude review once` to request a fresh pass.
