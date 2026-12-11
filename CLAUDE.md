# Working on ZwackESP32

These rules apply to every change, whether a person or an AI session makes it.
They also apply to an AI session that only answers questions about the project.

## Spec first, then code, then the rest of the docs

`docs/SPEC.md` describes what the firmware does, and `docs/DECISIONS.md` records
why. They lead, and the code follows. Make every change in this order:

1. **Spec.** Update `docs/SPEC.md` to describe the new or changed behaviour
   before writing code. If the change makes a choice (a library, a protocol
   detail, a UI layout, a trade-off), add a `D-xxx` row to `docs/DECISIONS.md`
   with the decision, the reason, the date and who decided. If something is
   still undecided, add a `Q-xxx` row instead of guessing.
2. **Code.** Implement what the spec now says. If the code has to differ from
   the spec, go back and change the spec first; never leave them disagreeing.
3. **User-facing docs.** Update `README.md` (commands, pairing, hardware, the
   screen images in `docs/images/`) and `docs/FUTURE-WORK.md` to match.
4. **Verify.** Re-read the README sections and spec sections you touched
   against the final code. Search for sentences the change made untrue
   (for example `grep -rn "not used\|planned\|yet" README.md docs/`).

A pull request that changes `src/`, `platformio.ini`, `scripts/` or
`.github/workflows/` must also change `docs/SPEC.md` or `docs/DECISIONS.md`.
CI enforces this (`.github/workflows/docs-check.yml`). For a change that truly
has no effect on behaviour or decisions (a typo, a comment, a pure refactor),
add the `docs-not-needed` label to the PR and say why in its description.

## Decision log rules

- Add rows at the bottom with the next number. Never renumber or delete rows.
- To reverse a decision, add a new row and mark the old one
  "Superseded by D-xxx".
- When a `Q-xxx` gets an answer, set it to "Resolved <date>: <answer> (D-xxx)".
- Record who decided. Christopher owns the project and makes the final call
  on anything that changes what the device does.

## Docs must never be stale

Stale documentation counts as a bug. If you notice text that no longer matches
the code, fix it in the same pull request, or open a separate docs-only pull
request right away.
