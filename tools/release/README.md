# Zenchii offline release tooling

These helpers prepare release assets locally. They never publish a release, create a tag, contact GitHub, or generate keys. Only run them with keys supplied by an authorized release operator.

## Build

The tools are disabled by default:

```bat
cmake -S . -B build/release-tools -DZENCHII_BUILD_RELEASE_TOOLS=ON
cmake --build build/release-tools --target zenchii-update-sign
```

## Package the wrapper-less Windows ZIP

`package_windows.ps1` stages a disposable copy of the build output, runs `windeployqt` into that copy, adds the required licenses/docs, rejects prohibited files, verifies the archive layout, and writes a `.sha256` sidecar.

```powershell
./tools/release/package_windows.ps1 `
  -BinDir build/release/bin `
  -SourceDir . `
  -QtDir "$env:QT_ROOT_DIR" `
  -OutputZip Zenchii-0.2.0-windows-x86_64.zip `
  -SymbolsDir build/release/symbols
```

The ZIP must contain `Zenchii.exe` at its root, with no wrapper directory. Test executables, `.pdb` files, FlyHigh model files, Nsight Aftermath files, and user data are rejected.

## Produce signed update assets

`zenchii-update-sign make` reads the ZIP and two PEM files from disk: a release key that signs the update manifest, and a root key that signs the trust store. It writes:

- `zenchii-trust-store.json`
- `zenchii-trust-store.json.sig`
- `zenchii-update-manifest.json`
- `zenchii-update-manifest.json.sig`
- `<asset>.sha256`

```bat
zenchii-update-sign.exe make ^
  --zip Zenchii-0.2.0-windows-x86_64.zip ^
  --version 0.2.0 --tag v0.2.0 --channel stable ^
  --platform windows-x86_64 --min-updater-version 0.2.0 ^
  --release-key-id <approved-key-id> ^
  --release-key <release-private.pem> --root-key <root-private.pem> ^
  --trust-version <monotonic-integer> ^
  --out signed-assets
```

Verify before publication:

```bat
zenchii-update-sign.exe verify ^
  --zip Zenchii-0.2.0-windows-x86_64.zip ^
  --out signed-assets --root-public-key <root-public.pem> ^
  --version 0.2.0 --tag v0.2.0 --channel stable ^
  --platform windows-x86_64
```

`verify` checks the root signature, release-key signature, manifest fields, ZIP hash/size, and every entry's size/hash. Keep PEM files out of the source tree and out of release artifacts. Generated test keys used for local validation are not production keys.

## Current production gate

`src/frontend_common/update/trust_config.h` intentionally has an empty embedded root key, so production discovery remains fail-closed until a root key is provisioned under separate explicit approval. HTTPS-only discovery remains unchanged.
