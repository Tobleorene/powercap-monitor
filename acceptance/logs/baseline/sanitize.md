|T0|MSR0 → same|valid=1 W=25 peakOK=1|valid=1 W=25 peakOK=1|PASS|—|E76|
|T1|MSR0 → MMIO0|valid=0 peakOK=1|valid=1 peakOK=1|FAIL|Medium|E76|
|T2|MSR0 → MSR1|valid=0 peakOK=1|valid=1 peakOK=1|FAIL|Medium|E76|
|T3|MSR0 → same at index 1|valid=0 peakOK=1|valid=0 peakOK=1|PASS|—|E76|
|T4|MSR0 → missing|valid=0 peakOK=1|valid=0 peakOK=1|PASS|—|E76|
|T5|Prime / wrap / range / interval 99000000 100000000 1|valid=0 peakOK=1|valid=0 peakOK=1|PASS|—|E64|
|T6|Prime / wrap / range / interval 1000000 100000000 2|valid=1 W=2 peakOK=1|valid=1 W=2 peakOK=1|PASS|—|E64|
|T7|Prime / wrap / range / interval 2000000 90000000 3|valid=0 peakOK=1|valid=0 peakOK=1|PASS|—|E64|
|T8|Prime / wrap / range / interval 3000000 90000000 inf|valid=0 peakOK=1|valid=0 peakOK=1|PASS|—|E64|
|T9|Prime / wrap / range / interval 4000000 90000000 nan|valid=0 peakOK=1|valid=0 peakOK=1|PASS|—|E64|
|T10|Prime / wrap / range / interval 4000000 90000000 3|valid=0 peakOK=1|valid=0 peakOK=1|PASS|—|E64|
|I1|Dual initial|VerifiedZones=2 RequiredZones=2 Enforcing=1 PowerValid=0 peakOK=1|VerifiedZones=2 RequiredZones=2 Enforcing=1 PowerValid=0 peakOK=1|PASS|—|D547|
|I2|Known MMIO gone before scan|RequiredZones=2 Enforcing=0 Partial=1 peakOK=1|RequiredZones=1 Enforcing=1 Partial=0 peakOK=1|FAIL|Critical|D78 R908|
|I3|Set while known MMIO absent|ok=-1 target=25 writes=0 msr=25/25 saved=25000000 peakOK=1|ok=1 target=35 writes=2 msr=35/35 saved=35000000 peakOK=1|FAIL|Critical|D190|
|I4|MMIO returns with different pair|RequiredZones=2 Enforcing=0 Partial=1 peakOK=1|RequiredZones=2 Enforcing=0 Partial=1 peakOK=1|PASS|—|D547|
|I5|Reconcile both after return|ok=1 msr=25/25 mmio=25/25 peakOK=1|ok=1 msr=25/25 mmio=25/25 peakOK=1|PASS|—|D190|
|I6|Fresh PL2 drift|Partial=1 Enforcing=0 VerifiedZones=1 Verify=drift-detected peakOK=1|Partial=1 Enforcing=0 VerifiedZones=1 Verify=drift-detected peakOK=1|PASS|—|R908|
|I7|External lower PL1|Enforcing=1 EffectiveWatts=20.00 RequestedWatts=25.00 Verify=external-limit peakOK=1|Enforcing=1 EffectiveWatts=20.00 RequestedWatts=25.00 Verify=external-limit peakOK=1|PASS|—|R908|
|I8|Unreadable second backend|Enforcing=0 Partial=1 Verify=unavailable peakOK=1|Enforcing=0 Partial=1 Verify=unavailable peakOK=1|PASS|—|R908|
|I9|No scan after previous success|Enforcing=0 Verify=unavailable peakOK=1|Enforcing=0 Verify=unavailable peakOK=1|PASS|—|D547|
|Z0|single|ok=1 writes=2 peakOK=1|ok=1 writes=2 peakOK=1|PASS|—|R520|
|Z1|telemetry|ok=1 writes=2 peakOK=1|ok=1 writes=2 peakOK=1|PASS|—|R520|
|Z2|locked|ok=-1 writes=0 peakOK=1|ok=-1 writes=0 peakOK=1|PASS|—|R520|
|Z3|missing|ok=-1 writes=0 peakOK=1|ok=-1 writes=0 peakOK=1|PASS|—|R520|
|Z4|nameless|ok=-1 writes=0 peakOK=1|ok=-1 writes=0 peakOK=1|PASS|—|R520|
|Z5|duplicate|ok=-1 writes=0 peakOK=1|ok=-1 writes=0 peakOK=1|PASS|—|R520|
|Z6|MMIO only|ok=1 writes=2 peakOK=1|ok=1 writes=2 peakOK=1|PASS|—|R520|
|S0|Refresh invalid PL1|ok=0 writes=0 msr=?/65 peakOK=1|ok=1 writes=2 msr=25/25 peakOK=1|FAIL|Critical|R148 R636|
|S1|Refresh invalid PL2|ok=0 writes=0 msr=65/? peakOK=1|ok=1 writes=2 msr=25/25 peakOK=1|FAIL|Critical|R148 R636|
|S2|Refresh invalid both|ok=0 writes=0 msr=?/? peakOK=1|ok=1 writes=2 msr=25/25 peakOK=1|FAIL|Critical|R148 R636|
|S3|Refresh invalid role|ok=0 writes=0 msr=65/65 peakOK=1|ok=0 writes=0 msr=65/65 peakOK=1|PASS|—|R148 R636|
|S4|Lower than minimum, valid|ok=1 writes=1 msr=12/25 peakOK=1|ok=1 writes=1 msr=12/25 peakOK=1|PASS|—|R636|
|S5|Within tolerance|ok=1 writes=0 msr=24.5/25.5 peakOK=1|ok=1 writes=0 msr=24.5/25.5 peakOK=1|PASS|—|R636|
|S6|Ceiling below minimum|ok=0 writes=0 peakOK=1|ok=0 writes=0 peakOK=1|PASS|—|R636|
|S7|Explicit increase|ok=1 msr=45/45 peakOK=1|ok=1 msr=45/45 peakOK=1|PASS|—|R636|
|boot0|boot 65/20|msr=25/20 writes=1 target=25 peakOK=1|msr=25/20 writes=1 target=25 peakOK=1|PASS|—|D96 R636|
|tick0|tick 65/20|msr=25/20 writes=1 target=25 peakOK=1|msr=25/20 writes=1 target=25 peakOK=1|PASS|—|D96 R636|
|resume0|resume 65/20|msr=25/20 writes=1 target=25 peakOK=1|msr=25/20 writes=1 target=25 peakOK=1|PASS|—|D96 R636|
|boot1|boot 20/65|msr=20/25 writes=1 target=25 peakOK=1|msr=20/25 writes=1 target=25 peakOK=1|PASS|—|D96 R636|
|tick1|tick 20/65|msr=20/25 writes=1 target=25 peakOK=1|msr=20/25 writes=1 target=25 peakOK=1|PASS|—|D96 R636|
|resume1|resume 20/65|msr=20/25 writes=1 target=25 peakOK=1|msr=20/25 writes=1 target=25 peakOK=1|PASS|—|D96 R636|
|boot2|boot 65/65|msr=25/25 writes=2 target=25 peakOK=1|msr=25/25 writes=2 target=25 peakOK=1|PASS|—|D96 R636|
|tick2|tick 65/65|msr=25/25 writes=2 target=25 peakOK=1|msr=25/25 writes=2 target=25 peakOK=1|PASS|—|D96 R636|
|resume2|resume 65/65|msr=25/25 writes=2 target=25 peakOK=1|msr=25/25 writes=2 target=25 peakOK=1|PASS|—|D96 R636|
|boot3|boot 20/20|msr=20/20 writes=0 target=25 peakOK=1|msr=20/20 writes=0 target=25 peakOK=1|PASS|—|D96 R636|
|tick3|tick 20/20|msr=20/20 writes=0 target=25 peakOK=1|msr=20/20 writes=0 target=25 peakOK=1|PASS|—|D96 R636|
|resume3|resume 20/20|msr=20/20 writes=0 target=25 peakOK=1|msr=20/20 writes=0 target=25 peakOK=1|PASS|—|D96 R636|
|A1|No config at startup|writes=0 target=0 peakOK=1|writes=0 target=0 peakOK=1|PASS|—|D724|
|A2|No cap|Enforcing=0 PowerValid=0 peakOK=1|Enforcing=0 PowerValid=0 peakOK=1|PASS|—|D547|
|A3|Second sample valid zero|PowerValid=1 PowerWatts=0 peakOK=1|PowerValid=1 PowerWatts=0 peakOK=1|PASS|—|D547|
|A4|Resume clears power sample|PowerValid=0 peakOK=1|PowerValid=0 peakOK=1|PASS|—|D676|
|A5|Compliant tick|drift=0 writes=0 peakOK=1|drift=0 writes=0 peakOK=1|PASS|—|D141|
|A6|Missing fresh reading at resume|writes=0 peakOK=1|writes=0 peakOK=1|PASS|—|D676|
|P10|MSR first, fault 1 write 1|ok=0 partial=1 msr=65/25 mmio=25/25 peakOK=1|ok=0 partial=1 msr=65/25 mmio=25/25 peakOK=1|PASS|—|R520|
|P11|MSR first, fault 1 write 2|ok=0 partial=1 msr=25/65 mmio=25/25 peakOK=1|ok=0 partial=1 msr=25/65 mmio=25/25 peakOK=1|PASS|—|R520|
|P12|MSR first, fault 1 write 3|ok=0 partial=1 msr=25/25 mmio=65/25 peakOK=1|ok=0 partial=1 msr=25/25 mmio=65/25 peakOK=1|PASS|—|R520|
|P13|MSR first, fault 1 write 4|ok=0 partial=1 msr=25/25 mmio=25/65 peakOK=1|ok=0 partial=1 msr=25/25 mmio=25/65 peakOK=1|PASS|—|R520|
|P14|MSR first, fault 2 write 1|ok=0 partial=1 msr=25/25 mmio=25/25 peakOK=1|ok=0 partial=1 msr=25/25 mmio=25/25 peakOK=1|PASS|—|R520|
|P15|MSR first, fault 3 write 4|ok=0 partial=1 msr=25/25 mmio=25/73 peakOK=1|ok=0 partial=1 msr=25/25 mmio=25/73 peakOK=1|PASS|—|R520|
|P16|MSR first, fault 4 write 2|ok=0 partial=1 msr=25/25 mmio=?/? peakOK=1|ok=0 partial=1 msr=25/25 mmio=?/? peakOK=1|PASS|—|R520|
|P20|MMIO first, fault 1 write 1|ok=0 partial=1 msr=25/25 mmio=65/25 peakOK=1|ok=0 partial=1 msr=25/25 mmio=65/25 peakOK=1|PASS|—|R520|
|P21|MMIO first, fault 1 write 2|ok=0 partial=1 msr=25/25 mmio=25/65 peakOK=1|ok=0 partial=1 msr=25/25 mmio=25/65 peakOK=1|PASS|—|R520|
|P22|MMIO first, fault 1 write 3|ok=0 partial=1 msr=65/25 mmio=25/25 peakOK=1|ok=0 partial=1 msr=65/25 mmio=25/25 peakOK=1|PASS|—|R520|
|P23|MMIO first, fault 1 write 4|ok=0 partial=1 msr=25/65 mmio=25/25 peakOK=1|ok=0 partial=1 msr=25/65 mmio=25/25 peakOK=1|PASS|—|R520|
|P24|MMIO first, fault 2 write 1|ok=0 partial=1 msr=25/25 mmio=25/25 peakOK=1|ok=0 partial=1 msr=25/25 mmio=25/25 peakOK=1|PASS|—|R520|
|P25|MMIO first, fault 3 write 4|ok=0 partial=1 msr=25/73 mmio=25/25 peakOK=1|ok=0 partial=1 msr=25/73 mmio=25/25 peakOK=1|PASS|—|R520|
|P26|MMIO first, fault 4 write 2|ok=0 partial=1 msr=?/? mmio=25/25 peakOK=1|ok=0 partial=1 msr=?/? mmio=25/25 peakOK=1|PASS|—|R520|
|P30|Second backend fails after first verifies|ok=-1 error=io.github.powercap.Error.Partial target=25 last=25000000 saved=25000000 peakOK=1|ok=-1 error=io.github.powercap.Error.Partial target=25 last=25000000 saved=25000000 peakOK=1|PASS|—|D210|
|P31|Partial response counts completed zones|error=io.github.powercap.Error.Partial reported=1 peakOK=1|error=io.github.powercap.Error.Partial reported=0 peakOK=1|FAIL|Medium|D210|
|P32|Watchdog keeps committed target|target=25 msr=25/25 mmio=25/25 saved=25000000 peakOK=1|target=25 msr=25/25 mmio=25/25 saved=25000000 peakOK=1|PASS|—|D141|
|P33|Persistence error after confirmed change|error=io.github.powercap.Error.Persist target=45 msr=45/45 mmio=45/45 saved=25000000 peakOK=1|error=io.github.powercap.Error.Persist target=45 msr=45/45 mmio=45/45 saved=25000000 peakOK=1|PASS|—|D219|
|P34|Restart uses durable target|target=25 msr=25/25 mmio=25/25 peakOK=1|target=25 msr=25/25 mmio=25/25 peakOK=1|PASS|—|D724|
|K1|Restart preserves unequal dual snapshots|stocks=2 kept=1 msr=25/25 mmio=25/25 peakOK=1|stocks=2 kept=1 msr=25/25 mmio=25/25 peakOK=1|PASS|—|D724|
|K2|Distinct stock restore|ok=1 msr=100/115 mmio=40/50 target=0 saved=0 peakOK=1|ok=1 msr=100/115 mmio=40/50 target=0 saved=0 peakOK=1|PASS|—|D346|
|K3|Restart missing MMIO retains snapshot|kept=1 stocks=2 peakOK=1|kept=0 stocks=1 peakOK=1|FAIL|High|D736|
|K4|Returning MMIO must recover own stock|mmio=40/50 peakOK=1|mmio=100/115 peakOK=1|FAIL|Critical|D78 D346|
|K5|Unmatched package with divergent stock|ok=-1 pkg=30/35 writes=0 peakOK=1|ok=1 pkg=100/115 writes=6 peakOK=1|FAIL|Critical|D78 D346|
|K6|Unknown stock|ok=-1 writes=0 peakOK=1|ok=-1 writes=0 peakOK=1|PASS|—|D346|
|K7|Legacy seeded stock|msr=100/115 ok=1 peakOK=1|msr=100/115 ok=1 peakOK=1|PASS|—|D736|
|K8|Clamped restore (see stderr)|msr=105/115 ok=1 peakOK=1|msr=105/115 ok=1 peakOK=1|PASS|—|R761|
|K9|Stock partial write must say partial|ok=-1 error=io.github.powercap.Error.Partial target=25 saved=25000000 peakOK=1|ok=-1 error=io.github.powercap.Error.Locked target=25 saved=25000000 peakOK=1|FAIL|High|D377|
|K10|Ambiguous required restore|ok=-1 target=25 saved=25000000 mmio=25/25 peakOK=1|ok=1 target=0 saved=0 mmio=25/25 peakOK=1|FAIL|Critical|R761|
|B1|PL4 only|ok=0 writes=0 peakOK=1|ok=0 writes=0 peakOK=1|PASS|—|R355|
|B2|Contradictory bounds|ok=0 writes=0 peakOK=1|ok=0 writes=0 peakOK=1|PASS|—|R355|
|B3|40/80 metadata, characterize max policy|max=80000000 source=fw peakOK=1|max=80000000 source=fw peakOK=1|PASS|—|R355|
|B4|Observed 115 dominates metadata 40/80|BoundsSource=observed-default MaxWatts=115 peakOK=1|BoundsSource=observed-default MaxWatts=115 peakOK=1|PASS|—|D547|
|B5|Explicit 95 vs metadata 40/80, policy only|msr=95/95 target=95 peakOK=1|msr=95/95 target=95 peakOK=1|PASS|—|R355|
|B6|Common interval|min=20000000 max=40000000 peakOK=1|min=20000000 max=40000000 peakOK=1|PASS|—|R419|
|B7|Clamp common|msr=40/40 mmio=40/40 peakOK=1|msr=40/40 mmio=40/40 peakOK=1|PASS|—|R520|
|N0|Reject 0|ok=0 writes=0 peakOK=1|ok=0 writes=0 peakOK=1|PASS|—|R520|
|N1|Reject -1|ok=0 writes=0 peakOK=1|ok=0 writes=0 peakOK=1|PASS|—|R520|
|N2|Reject nan|ok=0 writes=0 peakOK=1|ok=0 writes=0 peakOK=1|PASS|—|R520|
|N3|Reject inf|ok=0 writes=0 peakOK=1|ok=0 writes=0 peakOK=1|PASS|—|R520|
|N4|Reject -inf|ok=0 writes=0 peakOK=1|ok=0 writes=0 peakOK=1|PASS|—|R520|
|N5|Reject 1e300|ok=0 writes=0 peakOK=1|ok=0 writes=0 peakOK=1|PASS|—|R520|
|S8|Cached 65, external 10, read fault on PL1|ok=0 writes=0 msr=10/65 peakOK=1|ok=0 writes=2 msr=25/25 peakOK=1|FAIL|Critical|R148 R636|
|I10|Watchdog cannot prove full enforcement while missing|RequiredZones=2 Enforcing=0 peakOK=1|RequiredZones=1 Enforcing=0 peakOK=1|FAIL|High|D78|
|I11|After tick missing zone remains unresolved|RequiredZones=2 Enforcing=0 peakOK=1|RequiredZones=1 Enforcing=1 peakOK=1|FAIL|High|D141|
|K11|Fresh ambiguous restore without prior faults|ok=-1 target=25 saved=25000000 mmio=25/25 peakOK=1|ok=1 target=0 saved=0 mmio=25/25 peakOK=1|FAIL|Critical|R761|
|K12|Corrupt duplicate target ignored at startup|target=0 writes=0 msr=100/115 peakOK=1|target=45 writes=2 msr=45/45 peakOK=1|FAIL|High|D724|
|T11|GetStatus new source same slot/range|PowerValid=0 peakOK=1|PowerValid=1 peakOK=1|FAIL|Medium|E76 D547|
|T12|GetStatus changed range|PowerValid=0 peakOK=1|PowerValid=0 peakOK=1|PASS|—|E76 D547|
|T13|GetStatus lost counter|PowerValid=0 peakOK=1|PowerValid=0 peakOK=1|PASS|—|E76 D547|
|B8|Only firmware candidate 40, observed 115|BoundsSource=observed-default MaxWatts=115 peakOK=1|BoundsSource=observed-default MaxWatts=115 peakOK=1|PASS|—|R355|
|B9|Single metadata field, observed policy|msr=65/65 target=65 peakOK=1|msr=65/65 target=65 peakOK=1|PASS|—|R355|
|I12|Known backend lost all control files|RequiredZones=2 Enforcing=0 peakOK=1|RequiredZones=1 Enforcing=1 peakOK=1|FAIL|Critical|R94 D78|
