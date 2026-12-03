## Description:

After a nested Berry call (e.g. `tasmota.cmd()` on a Berry command), `tasmota.yield()` no longer fed the watchdog and the Berry timeout was lost.

- `tasmota.yield()` always feeds the watchdog
- Only the outermost Berry call arms and clears the timeout; nested calls share it

**Related issue (if applicable):** fixes #25371

## Checklist:
  - [ ] The pull request is done against the latest development branch
  - [ ] Only relevant files were touched
  - [ ] Only one feature/fix was added per PR and the code change compiles without warnings
  - [ ] The code change is tested and works with Tasmota core ESP8266 V.2.7.8
  - [ ] The code change is tested and works with Tasmota core ESP32 V.3.3.12-3 from Platform 2026.11.51
  - [ ] I accept the [CLA](https://github.com/arendst/Tasmota/blob/development/CONTRIBUTING.md#contributor-license-agreement-cla).

_NOTE: The code change must pass CI tests. **Your PR cannot be merged unless tests pass**_
