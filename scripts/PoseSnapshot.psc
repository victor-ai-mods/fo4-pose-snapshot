Scriptname PoseSnapshot Native Hidden
{Natives of PoseSnapshot.dll for the pose tour (PoseSnapshotTour.psc). Actors come as FormIDs (Game.GetForm): an
Actor returned from the DLL reached the script as None.}

; the FormID of the companion the DLL chose for the running tour (F10); 0: none
int Function TourActorID() native global

; a series of aiShots snapshots aiInterval ms apart into the tour's folder\asLabel (a running series ends); the step
; is shown on the HUD
Function SeriesStart(string asLabel, int aiShots, int aiInterval) native global

; ends the running series
Function SeriesStop() native global

; stops the actor with this FormID sneaking (Actor::StopSneaking - Papyrus has only StartSneaking)
Function StopSneaking(int aiActorID) native global

; the tour is over (aiResult: 0 done, 1 no one in a coat); F10 can start the next one
Function TourDone(int aiResult) native global

; a line in PoseSnapshot.log
Function Log(string asText) native global
