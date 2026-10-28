Scriptname PoseSnapshot Native Hidden
{Natives of PoseSnapshot.dll for the pose tour (PoseSnapshotTour.psc).}

; the actor in a WinterCoats coat nearest to the player (not the player); None when there is none
Actor Function CoatWearer() native global

; the companion the DLL chose for the running tour (F10)
Actor Function TourActor() native global

; a series of aiShots snapshots aiInterval ms apart into the tour's folder\asLabel (a running series ends); the step
; is shown on the HUD
Function SeriesStart(string asLabel, int aiShots, int aiInterval) native global

; ends the running series
Function SeriesStop() native global

; stops akActor sneaking (Actor::StopSneaking - Papyrus has only StartSneaking)
Function StopSneaking(Actor akActor) native global

; the tour is over (aiResult: 0 done, 1 no one in a coat); F10 can start the next one
Function TourDone(int aiResult) native global

; a line in PoseSnapshot.log
Function Log(string asText) native global
