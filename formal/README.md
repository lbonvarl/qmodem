# Checking qmodem's AT scheduler

[AtEngine.tla](AtEngine.tla) models the shared request path in
[AtEngine.cpp](../src/core/at/AtEngine.cpp). Run it from the repository root
with Java and [tla2tools.jar](https://github.com/tlaplus/tlaplus/releases/tag/v1.7.4).

```sh
cd formal
java -XX:+UseParallelGC -Xmx1g -cp /absolute/path/to/tla2tools.jar tlc2.TLC -metadir "$(mktemp -d)" AtEngine
```

From PowerShell at the repository root, with Java on PATH and `$jar` set to the absolute path of `tla2tools.jar`:

```powershell
$metadata = Join-Path ([IO.Path]::GetTempPath()) ("qmodem-tlc-" + [guid]::NewGuid())
Push-Location formal
try {
    java -XX:+UseParallelGC -Xmx1g -cp $jar tlc2.TLC -metadir $metadata AtEngine
} finally {
    Pop-Location
}
```

TLC reads [AtEngine.cfg](AtEngine.cfg) automatically. The supplied run explores
28,464 distinct states to depth 34 with TLC 2.19. A failure prints a trace.
Request IDs start at 1, 0 is the internal AT probe and -1 means idle.

## Workload and checks

The environment can submit any prefix of five requests, interleaved with
repeated opens, closes, cancellations and modem events. To change the scenario,
edit WorkPriority and WorkTag together and set NeedsUrc in the configuration
to the IDs that require both OK and a matching unsolicited result code (URC).
The default order is Poll, Action, Interactive, Action, Poll. Both actions
share a tag and require a URC. Both polls share another tag.

| Implementation | Model and expected behavior |
| --- | --- |
| send, startNext | StablePriority checks FIFO within each priority. Safety checks dispatch from the head with no active request or outstanding resync. |
| cancelTag, failAll | Accounting partitions issued IDs between queue, current and terminal results. Cancellation removes queued matches only. Closing completes pending work as closed. Terminal results cannot change. |
| handleLine | MatchingUrc and FinalOK accept either arrival order. Safety requires the complementary event to have arrived before successful completion. |
| open, finish, onTimeout | Opening marks resync due. A user timeout schedules a probe even with an empty queue. Probe timeout allows work to continue without another probe. |
| Gap, write and timeout processing | EngineState checks timer and port consistency. Progress requires each pending ID to reach a terminal result, including cancellation or failure. |

Compare with priorityOrder, cancellationCallbacksCanChangeQueue,
urcCompletedPing, earlyNordicNotification and timeoutThenResync in
[tst_atengine.cpp](../tests/tst_atengine.cpp).

## Assumptions and limits

Weak fairness lets a continuously enabled gap timer, synchronous write or
timeout eventually run. A silent modem is allowed. The finite workload
excludes starvation under endless higher-priority arrivals.

The model assumes plain AT or a ready transport. A write resolves before
the next external event. Gap and timeout are ordered events without real
durations. Closing abstracts explicit close and port loss. Callback batches
are atomic and follow-up submissions can occur after detachment. Results
record logical completion, so duplicate callback invocations with the same
status and reentrant signal handling are outside the checks.

Inputs are classified events. Partial URCs, echo and unrelated lines can
stutter. The URC predicate is assumed to stay satisfied once true. Non-OK
final codes including CONNECT share the "error" outcome for scheduling.
The model does not check parsing, stale reply attribution, CMUX negotiation,
device-specific workflows or C++ conformance.
