# ADR-007: Formula Engine Follows Excel Behaviour as its Specification

- **Status**: Proposed (minimal subset landed and tested)
- **Date**: 2026-12-23

## Context

Mathematically, `1900` is not a leap year, `"" = 0` does not hold, and precision is governed only by
IEEE 754. But when users compare results against Excel files, they expect Excel's behaviour — not
mathematical correctness.

## Decision

The formula engine takes the **Excel behaviour specification** as its sole source of truth, covering at
minimum:

- **1900 date system**: serial 1 = 1900-01-01, deliberately retaining 1900-02-29 (the Lotus 1-2-3 compatibility bug)
- **15 significant digits**: display 15 digits, never misleading 17-digit floating-point tails
- **Three-state blanks**: strict distinction between `EmptyCell` / `EmptyString` / `Zero`
- **Error propagation**: `#DIV/0!` / `#VALUE!` / `#REF!` / `#NAME?` / `#NUM!` / `#NULL!`

See `src/formula` and `tests/unit/formula_test.cpp` (1900-02-29 and 15-digit truncation already verified).

## Rationale

Compatibility is the product's first-priority goal. Disagreeing with Excel — even when mathematically
"more correct" — is a bug in real-world work.

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Implement mathematical semantics | Formula results diverge from Excel when opening real xlsx files |
| Reuse HyperFormula | 4.0.0 switched to a proprietary license; 3.5.0 is unmaintained; breaks the all-open-source requirement |

## Consequences

An Excel behaviour specification suite and ongoing edge-case maintenance for 400 functions must be
built and sustained; this investment cannot be skipped.
