Scriptname PoseSnapshotTour Hidden
{The pose tour: PoseSnapshot.dll calls Tour() on F10. The companion in a WinterCoats coat stands, walks ahead along
her facing, runs back, walks ahead sneaking, sneaks on the spot (the kneel) and walks back, a snapshot series per step
(PoseSnapshot\tour_<stamp>\<step>) - the poses for fitting the coat's cloth. The player stands still meanwhile.}

; how far ahead she walks (game units, 600 = 8.5 m)
float Function Distance() global
	return 600.0
EndFunction

; she paths to akTarget (afRun: 0 walk, 1 run) while a series runs
Function Path(Actor akActor, ObjectReference akTarget, string asStep, float afRun, int aiInterval) global
	PoseSnapshot.SeriesStart(asStep, 200, aiInterval)
	float t0 = Utility.GetCurrentRealTime()
	bool ok = akActor.PathToReference(akTarget, afRun)
	PoseSnapshot.SeriesStop()
	PoseSnapshot.Log(asStep + ": path " + ok + " in " + (Utility.GetCurrentRealTime() - t0) + " s, " + \
		akActor.GetDistance(akTarget) + " from the target, sneaking " + akActor.IsSneaking())
EndFunction

; a series while she stays where she is
Function Still(Actor akActor, string asStep, float afSeconds) global
	PoseSnapshot.SeriesStart(asStep, (afSeconds * 4.0) as int, 250)
	Utility.Wait(afSeconds)
	PoseSnapshot.SeriesStop()
	PoseSnapshot.Log(asStep + ": sneaking " + akActor.IsSneaking())
EndFunction

; the companion: the one in a coat the DLL found on the main thread (TourActor)
Function Tour() global
	PoseSnapshot.Log("Tour() entered")
	Actor a = Game.GetForm(PoseSnapshot.TourActorID()) as Actor
	PoseSnapshot.Log("actor " + a)
	If a == None
		PoseSnapshot.TourDone(1)
		Return
	EndIf
	Form xmarker = Game.GetForm(0x0000003B)
	ObjectReference home = a.PlaceAtMe(xmarker)
	ObjectReference ahead = a.PlaceAtMe(xmarker)
	float z = a.GetAngleZ()
	ahead.MoveTo(a, Distance() * Math.Sin(z), Distance() * Math.Cos(z), 0.0)
	PoseSnapshot.Log("tour: " + a + ", angle " + z)

	Still(a, "1_stand", 3.0)
	Path(a, ahead, "2_walk", 0.0, 200)
	Path(a, home, "3_run", 1.0, 100)
	a.StartSneaking()
	Utility.Wait(1.0)
	Path(a, ahead, "4_sneak_walk", 0.0, 200)
	Utility.Wait(1.0)
	Still(a, "5_sneak_stand", 4.0)
	PoseSnapshot.StopSneaking(a.GetFormID())
	Utility.Wait(1.0)
	Path(a, home, "6_walk_back", 0.0, 200)

	home.Delete()
	ahead.Delete()
	PoseSnapshot.TourDone(0)
EndFunction
