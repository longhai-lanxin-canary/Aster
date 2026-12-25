# Contributing

Thanks for considering a contribution to Aster Office. The project is in its **foundation** stage:
architectural boundaries and coding standards are established, and issues labelled `good first issue`
are a good place to start.

## Read Before Developing

1. [Architecture Plan](docs/architecture/aster-architecture-plan.md) *(Chinese archive)* — six-layer architecture, three principles, and key design decisions
2. [ADR Index](docs/adr/README.md) — accepted and pending decisions
3. [Roadmap](docs/roadmap.md) — exit-criteria driven, with no calendar deadlines

## Hard Constraints (enforced by CI)

- **Zero network dependency**: do not introduce Qt Network, libcurl, sockets, or any networking API; CI runs under `unshare -n` and scans undefined symbols
- **Strictly downward dependencies**: upper layers may depend on lower layers, never the reverse; the format adaptation layer works only through L2 pure-data interfaces
- **Unified font stack**: layout must use HarfBuzz + ICU + FreeType, never DirectWrite / CoreText directly
- **No silent drops**: every unmodelled construct must enter the Preserve Bag or be explicitly listed in the Fidelity Matrix
- **Warnings are errors**: `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Werror`

## Local Build

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
./build/dev/tools/asterc/asterc info
bash tools/offline-check/check_network.sh build/dev
```

## Commits and Reviews

- Branch naming: `feat/<module>-<summary>` / `fix/<module>-<summary>` / `docs/<summary>`
- Commit messages follow Conventional Commits: `feat(model): ...` / `fix(formula): ...`
- Every PR must include: motivation, the related ADR or issue, unit tests, and offline-audit results
- When changing an architectural boundary or adding a dependency, submit an ADR proposal before writing code

## License

Core libraries and the format adaptation layer are MPL-2.0, the application layer is Apache-2.0, and
documentation is CC-BY-4.0. By contributing you agree to license your work under the corresponding terms.
