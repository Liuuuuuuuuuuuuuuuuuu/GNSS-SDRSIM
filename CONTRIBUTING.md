# Contributing

## Workflow

1. Branch from the intended base branch.
2. Keep unrelated changes out of the same commit.
3. Do not commit credentials, private keys, local `.env.local`, captured radio
   traffic containing personal data, or generated runtime logs.
4. Explain hardware, CUDA, UHD and RF assumptions in the Pull Request.

## Required checks

```bash
make check-deps
make test-path-model
make test-rid-runtime
make test-global-state
make test-sanitize
make source-check
bash scripts/tests/run_verification_tests.sh auto
```

For CUDA or USRP changes also run:

```bash
make cuda-smoke
bash scripts/tests/checks/check_usrp_ready.sh
```

Record GPU model, driver, CUDA Toolkit, UHD version, USRP model, USB link speed
and whether RF testing used a cable/attenuator or shielded enclosure.

## Code and safety

- C code must remain C11-compatible; C++ code must remain C++17-compatible.
- Shared state must use the existing atomic/snapshot interfaces rather than
  introducing raw cross-thread globals.
- Validate interface names, HCI identifiers, ports and paths before launching
  external commands.
- New CUDA allocations, streams and events must have deterministic cleanup.
- Tests must not transmit RF or mutate host network/radio configuration.
- Never test over the air without authorization and RF containment.

## Licensing

By submitting a contribution, you confirm that you have the right to submit
it and agree that it is provided under the repository's MIT License. Do not
submit third-party code, data, fonts or assets unless their license permits the
intended use and the required attribution/license text is included.
