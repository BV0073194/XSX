Read `AGENTS.md` first, then `docs/platform/seriesx-systemos-bootstrap.md`. The spec wins over anything in chat history.

- Tier 1 = SystemOS kernel exploit, gated to builds 25398.4478 / .4908 / .4909. That is the only tier to build for.
- `vendor/` is read-only. `post_exploit()` is wrapped by `payload_entry()`; never edit the wrapper's ABI.
- Work in small diffs. Show the diff before writing.
- Use tasks from `.vscode/tasks.json`. If a task is missing, add it rather than typing a shell command.
- Do not ask clarifying questions. Defaults are in spec section 10.