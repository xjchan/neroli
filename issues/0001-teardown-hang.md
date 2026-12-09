# Teardown hangs after the first frames

## Symptom (first round, 2026-12-09 morning)

With EasyCast's Mali ICD, the Azahar core rendered 10 frames:

```text
Vulkan: Mali-G52 api 1.3.303
Device: Mali-G52
Driver: 29.1.0
frames=10 time=0.92s
```

Then the test process did not exit; `timeout 30` killed it with status 143.
The last core log line was `retro_unload_game: Unloading game...`.

## What was tried (second round, same day)

`scripts/probe-teardown.sh` runs the same 10-frame headless test, then dumps
every thread's kernel stack and kills the process if it is still alive after 12
seconds.  Run three times in one boot:

```text
pid=1011 frames=10 wait=12s
=== exited rc=0
frames=10 time=0.59s
context_destroy
retro_unload_game: Unloading game...
Shutdown OK
retro_deinit: Shutting down core...
```

All three runs exited 0.  The later 300–600 frame KMS runs (including the app
installed through the package) also end with `Shutdown OK` and exit 0.

## Conclusion

Not reproducible with the current core and frontend.  The most likely
difference from the morning run is device state: the morning session had loaded
and unloaded `mali_kbase` repeatedly without a reboot before the failing run.
The hang was not in the code paths we suspected enough to instrument: the
frontend does `vkDeviceWaitIdle`, then `context_destroy`, then
`retro_unload_game`, and the core's `System::Shutdown()` completes.

`scripts/probe-teardown.sh` stays in the repository for the next time it shows
up (it prints each thread's `wchan` and kernel stack, and `SIGSEGV` handlers in
both the core and `vk_kms` print backtraces).

## Still to check

- 30-minute run and a repeat after a cold boot (M4).
- A run that is killed while the GPU is busy: does `rmmod mali_kbase` still
  succeed and does Panfrost come back?  The launcher retries `rmmod` for 10 s.
