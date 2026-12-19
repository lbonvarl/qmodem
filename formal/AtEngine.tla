------------------------------ MODULE AtEngine ------------------------------
EXTENDS Integers, Sequences, FiniteSets

\* IDs are allocated in submission order. Lower priority numbers run first.
CONSTANTS Priority, Tag, NeedsUrc
WorkPriority == <<2, 1, 0, 1, 2>>
WorkTag == <<"radio", "ping", "terminal", "ping", "radio">>
Ids == DOMAIN Priority
ASSUME /\ Priority \in [1..Len(Priority) -> 0..2]
       /\ Tag \in [Ids -> STRING]
       /\ NeedsUrc \subseteq Ids

VARIABLES port, gap, sync, queue, current, phase, issued, result
vars == <<port, gap, sync, queue, current, phase, issued, result>>

Idle == -1
Probe == 0
Queued == {queue[i] : i \in DOMAIN queue}
Pending == Queued \cup ({current} \cap Ids)
Finished == {i \in Ids : result[i] # "none"}

Init ==
    /\ port = FALSE /\ gap = FALSE /\ sync = FALSE
    /\ queue = <<>> /\ current = Idle /\ phase = "idle"
    /\ issued = 0 /\ result = [i \in Ids |-> "none"]

Open ==
    /\ ~port
    /\ port' = TRUE /\ sync' = TRUE
    /\ UNCHANGED <<gap, queue, current, phase, issued, result>>

\* close / lost: failAll detaches the entire batch before callbacks.
Close ==
    /\ port
    /\ port' = FALSE /\ gap' = FALSE /\ sync' = FALSE
    /\ queue' = <<>> /\ current' = Idle /\ phase' = "idle"
    /\ result' = [i \in Ids |-> IF i \in Pending THEN "closed" ELSE result[i]]
    /\ UNCHANGED issued

Insert(i) ==
    LET before == SelectSeq(queue, LAMBDA j : Priority[j] <= Priority[i])
        after  == SelectSeq(queue, LAMBDA j : Priority[j] > Priority[i])
    IN before \o <<i>> \o after

Send ==
    /\ issued < Len(Priority)
    /\ issued' = issued + 1
    /\ IF port
       THEN /\ queue' = Insert(issued')
            /\ gap' = (gap \/ current = Idle)
            /\ UNCHANGED result
       ELSE /\ result' = [result EXCEPT ![issued'] = "closed"]
            /\ UNCHANGED <<queue, gap>>
    /\ UNCHANGED <<port, sync, current, phase>>

Cancel(t) ==
    LET batch == {i \in Queued : Tag[i] = t}
    IN /\ batch # {}
       /\ queue' = SelectSeq(queue, LAMBDA i : Tag[i] # t)
       /\ result' = [i \in Ids |-> IF i \in batch THEN "aborted" ELSE result[i]]
       /\ UNCHANGED <<port, gap, sync, current, phase, issued>>

\* A scheduled gap timer may fire after cancellation emptied the queue.
StartNext ==
    /\ port /\ gap /\ current = Idle
    /\ gap' = FALSE /\ sync' = FALSE
    /\ current' = IF sync THEN Probe ELSE IF queue = <<>> THEN Idle ELSE Head(queue)
    /\ queue' = IF sync \/ queue = <<>> THEN queue ELSE Tail(queue)
    /\ phase' = IF current' = Idle THEN "idle" ELSE "writing"
    /\ UNCHANGED <<port, issued, result>>

Finish(status) ==
    /\ current # Idle
    /\ sync' = (status = "timeout" /\ current # Probe)
    /\ gap' = (queue # <<>> \/ sync')
    /\ current' = Idle /\ phase' = "idle"
    /\ result' = IF current = Probe THEN result
                 ELSE [result EXCEPT ![current] = status]
    /\ UNCHANGED <<port, queue, issued>>

WaitFor(p) ==
    /\ phase' = p
    /\ UNCHANGED <<port, gap, sync, queue, current, issued, result>>

\* Matching URC means the request's completion predicate is satisfied.
MatchingUrc ==
    /\ current \in NeedsUrc
    /\ CASE phase = "reply" -> WaitFor("early")
         [] phase = "waiting" -> Finish("ok")
         [] OTHER -> FALSE

FinalOK ==
    /\ phase \in {"reply", "early"}
    /\ IF current \in NeedsUrc /\ phase = "reply"
       THEN WaitFor("waiting")
       ELSE Finish("ok")

Write == phase = "writing" /\ (WaitFor("reply") \/ Finish("closed"))
Timeout == phase \in {"reply", "early", "waiting"} /\ Finish("timeout")
Events ==
    \/ Open \/ Close \/ Send
    \/ \E i \in Queued : Cancel(Tag[i])
    \/ StartNext \/ MatchingUrc \/ FinalOK
    \/ (phase \in {"reply", "early"} /\ Finish("error"))
    \/ Timeout

Next == IF phase = "writing" THEN Write ELSE Events
Spec == Init /\ [][Next]_vars /\ WF_vars(StartNext) /\ WF_vars(Write) /\ WF_vars(Timeout)

TypeOK ==
    /\ {port, gap, sync} \subseteq BOOLEAN
    /\ queue \in Seq(Ids) /\ current \in Ids \cup {Idle, Probe}
    /\ issued \in 0..Len(Priority)
    /\ phase \in {"idle", "writing", "reply", "early", "waiting"}
    /\ result \in [Ids -> {"none", "closed", "aborted", "ok", "error", "timeout"}]

Accounting ==
    /\ Pending \cup Finished = 1..issued
    /\ Pending \cap Finished = {}
    /\ current \notin Queued /\ Cardinality(Queued) = Len(queue)

StablePriority ==
    \A a,b \in DOMAIN queue :
        a < b => LET i == queue[a]
                     j == queue[b]
                 IN Priority[i] < Priority[j] \/ (Priority[i] = Priority[j] /\ i < j)

EngineState ==
    /\ (current = Idle) = (phase = "idle")
    /\ (phase \in {"early", "waiting"} => current \in NeedsUrc)
    /\ (~port => current = Idle /\ queue = <<>> /\ ~gap /\ ~sync)
    /\ (gap \/ sync => current = Idle)
    /\ (current = Idle /\ queue # <<>> => gap)

StepOK ==
    /\ \A i \in Finished : result'[i] = result[i]
    /\ (current' \in Ids /\ current' # current =>
           current = Idle /\ ~sync /\ queue # <<>> /\ current' = Head(queue))
    /\ (current \in NeedsUrc /\ result'[current] = "ok" =>
           phase \in {"early", "waiting"})
    /\ (current \in Ids /\ result'[current] = "timeout" => sync' /\ gap')
    /\ (current = Probe /\ current' = Idle => ~sync')
    /\ (port /\ ~port' => \A i \in Pending : result'[i] = "closed")
    /\ (current \in Ids => result'[current] # "aborted")
    /\ (~port /\ port' => sync')

Safety == [][StepOK]_vars
Progress == \A i \in Ids : (i \in Pending) ~> (i \in Finished)
=============================================================================
