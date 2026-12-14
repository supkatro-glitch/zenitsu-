# Zenitsu Thunder LS — Forge CI preparation

This repository is a **cloud-build preparation scaffold**, not a finished gameplay plugin.

## What is included

- `.github/workflows/build-nro.yml`: GitHub Actions workflow that installs Rust nightly + `rust-src`, installs the official `cargo-mhgu-forge`, generates a Forge project using `cargo forge new`, and runs `cargo forge build --release`.
- `legacy-c/zenitsu_ls_v1.2.c`: the supplied C implementation retained as source material for the integration/porting stage.

## Important status

The workflow currently builds the official **empty Forge starter scaffold** to verify that the cloud toolchain can produce an NRO. It does **not** compile or link `legacy-c/zenitsu_ls_v1.2.c` into the NRO. The C source uses exported callbacks and function declarations that have not yet been mapped to the current Rust `#[forge::entry]` / `Plugin` lifecycle. Treating the scaffold NRO as the Zenitsu effect plugin would be incorrect.

The C source also contains camera offsets and instruction signatures that remain unverified against the exact MHGU executable. Its runtime hooks must remain disabled on signature mismatch.

## Run it

1. Create an empty GitHub repository and upload these files, preserving folder structure.
2. In GitHub, open **Actions** and enable workflows if prompted.
3. Run **Forge NRO scaffold build** using **Run workflow**, or push to `main`.
4. Download the artifact named `zenitsu-thunder-ls-nro-SCAFFOLD-ONLY`.

A successful run verifies only the Forge cloud build path. The next development step is porting/integrating the effect implementation against the current Forge plugin API, then building and testing that real plugin on the target game.

## Official build references

- https://github.com/Fexty12573/forge-rs
- https://crates.io/crates/cargo-mhgu-forge
