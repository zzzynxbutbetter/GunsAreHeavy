# Known gaps (owner-confirmed, not derivable from code)

- **`LoweringBlock.cpp`** — an earlier reactive correction via `GetGraphVariable` was disabled
  due to unspecified stability issues and isn't expected to return; there's no recoverable
  detail behind it.
- **`RaiseSuppression.cpp`** — the movement-reversal detector's thresholds (0.5 "pure axis"
  magnitude, 0.2 cross-axis tolerance, -0.1 sign-flip product) are arbitrary values arrived at
  through playtesting, not derived from a formula. Treat as empirically-tuned magic constants
  with no deeper rationale to recover (also noted in `RaiseSuppression.md`).
