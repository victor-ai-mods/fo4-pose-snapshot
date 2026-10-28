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

; the coats to walk (PoseSnapshot.ini TourItems=<plugin>|<start of the name>); 0: the coat she wears
int Function TourCoatCount() native global

; coat aiIndex: its FormID / its folder in the tour's (<n>_<model>)
int Function TourCoat(int aiIndex) native global
string Function TourCoatDir(int aiIndex) native global

; coat aiIndex goes on now (the HUD, the log)
Function TourCoatStart(int aiIndex) native global

; the FormID of the coat she wore when the tour started (put back at its end), 0: none
int Function TourWornCoat() native global

; F10 was pressed during the tour: stop after the running step
bool Function TourCancelled() native global

; the tour is over (aiResult: 0 done, 1 no one in a coat, 2 no PoseSnapshot.esp, 3 stopped); F10 can start the next
Function TourDone(int aiResult) native global

; a line in PoseSnapshot.log
Function Log(string asText) native global
