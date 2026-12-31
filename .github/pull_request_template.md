## What does this change?

<!-- A short description, and the issue it fixes if there is one (for example: Fixes #12). -->

## Checklist

- [ ] `ctest --test-dir build --output-on-failure` passes
- [ ] I ran the app (or `./build/safe-disk-cleaner --report`) and it still works
- [ ] If I changed `src/core/helper_ops.cpp` or `src/core/policy.cpp`: every input is checked against a whitelist or a strict
      pattern, the system's current state is re-checked, and I added a test that tries to misuse the
      new code (see CONTRIBUTING.md)
