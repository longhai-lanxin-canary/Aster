# Performance Baselines (Target Values, Not Yet Measured)

> The figures below are **engineering targets, not measured results**. Once Phase 5 meets them,
> they enter the CI ratchet: metrics may only tighten, and any regression must be explained and
> explicitly approved in a PR.

| Scenario | Target | Measurement Environment |
|---|---|---|
| Cold start to editable | < 1.5 s | Win11 + 8 cores + 16 GB |
| Open a 50 MB / 50k-word docx | < 2.0 s | Same |
| First visible page laid out | < 0.8 s | Same |
| Scrolling | 60 fps, dropped frames < 5% | Same |
| Input latency | p50 < 16 ms / p99 < 50 ms | Same |
| Save a 20 MB docx | < 1.5 s | Same |
| Full recalc of 1M cells | < 3.0 s | 16 cores |
| Scrolling 100k table rows | ≥ 60 fps | Same |
| Idle memory (1 document) | < 250 MB | Same |
| Idle memory (5 documents) | < 600 MB | Same |

## Ratchet Mechanism

- Benchmark results for each release are written to `tests/perf/` as the lower bound for the next release
- Any metric regression fails CI unless accompanied by an explicitly approved ADR/issue explanation
- Performance measurements must run offline (`unshare -n`) to avoid background network interference
