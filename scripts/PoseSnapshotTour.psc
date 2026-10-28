Scriptname PoseSnapshotTour Hidden
{The pose tour: PoseSnapshot.dll calls Tour() on F10. The companion in a WinterCoats coat stands, walks away from the
player, runs back, walks away sneaking, sneaks on the spot (the kneel) and walks back, a snapshot series per step
(PoseSnapshot\tour_<stamp>\<step>) - the poses for fitting the coat's cloth. The player stands still meanwhile.
She is moved by AI packages on the aliases of PST_TourQuest (PoseSnapshot.esp, priority 100 - over her follow package
of Followers, 90): PathToReference / StartSneaking from a script lost to that package at once (2026-10-28).}

; how far she walks (game units, 600 = 8.5 m)
float Function Distance() global
	return 600.0
EndFunction

; the quest's aliases (build_esp.py): 0 Target, 1 Walk, 2 Run, 3 SneakWalk, 4 SneakHold
ReferenceAlias Function Role(Quest akQuest, int aiAlias) global
	return akQuest.GetAlias(aiAlias) as ReferenceAlias
EndFunction

; she takes the role aiRole (its package) towards akDest; the aliases, the quest and her package into the log, the AI
; reset once when her package is not the role's: a companion given a command ("go there", CommandMode_Travel) keeps
; it - EvaluatePackage without the reset is blocked then (AIProcess::QBlockPackageEvalForCompanionCommand)
ReferenceAlias Function Assign(Quest akQuest, Actor akActor, int aiRole, ObjectReference akDest, string asStep) global
	ReferenceAlias target = Role(akQuest, 0)
	ReferenceAlias r = Role(akQuest, aiRole)
	target.ForceRefTo(akDest)
	r.ForceRefTo(akActor)
	akActor.EvaluatePackage()
	Utility.Wait(0.5)
	Package p = akActor.GetCurrentPackage()
	PoseSnapshot.Log(asStep + ": quest running " + akQuest.IsRunning() + ", role " + r + " = " + r.GetReference() + \
		", target = " + target.GetReference() + ", package " + p)
	If p != Game.GetFormFromFile(0x800 + aiRole, "PoseSnapshot.esp") as Package
		akActor.EvaluatePackage(true)
		Utility.Wait(0.5)
		PoseSnapshot.Log(asStep + ": after the AI reset package " + akActor.GetCurrentPackage())
	EndIf
	return r
EndFunction

; she takes a role (its package) towards akDest while a series runs, until she is there or 30 s
Function Go(Quest akQuest, Actor akActor, int aiRole, ObjectReference akDest, string asStep, int aiInterval) global
	ReferenceAlias r = Assign(akQuest, akActor, aiRole, akDest, asStep)
	PoseSnapshot.SeriesStart(asStep, 300, aiInterval)
	float t0 = Utility.GetCurrentRealTime()
	float d = akActor.GetDistance(akDest)
	While d > 80.0 && Utility.GetCurrentRealTime() - t0 < 30.0
		Utility.Wait(0.25)
		d = akActor.GetDistance(akDest)
	EndWhile
	PoseSnapshot.SeriesStop()
	PoseSnapshot.Log(asStep + ": " + (Utility.GetCurrentRealTime() - t0) + " s, " + d + " from the target, sneaking " + \
		akActor.IsSneaking() + ", package " + akActor.GetCurrentPackage())
	r.Clear()
EndFunction

; a series while she stays (aiRole 0: no role - her own packages)
Function Still(Quest akQuest, Actor akActor, int aiRole, ObjectReference akDest, string asStep, float afSeconds) global
	ReferenceAlias r = None
	If aiRole > 0
		r = Assign(akQuest, akActor, aiRole, akDest, asStep)
		Utility.Wait(1.0)
	EndIf
	PoseSnapshot.SeriesStart(asStep, (afSeconds * 4.0) as int, 250)
	Utility.Wait(afSeconds)
	PoseSnapshot.SeriesStop()
	PoseSnapshot.Log(asStep + ": sneaking " + akActor.IsSneaking() + ", package " + akActor.GetCurrentPackage())
	If r
		r.Clear()
	EndIf
EndFunction

Function Tour() global
	PoseSnapshot.Log("Tour() entered")
	Actor a = Game.GetForm(PoseSnapshot.TourActorID()) as Actor
	Quest q = Game.GetFormFromFile(0x800, "PoseSnapshot.esp") as Quest
	PoseSnapshot.Log("actor " + a + ", quest " + q)
	If a == None
		PoseSnapshot.TourDone(1)
		Return
	EndIf
	If q == None
		PoseSnapshot.TourDone(2)
		Return
	EndIf
	q.Start()
	Form xmarker = Game.GetForm(0x0000003B)
	ObjectReference home = a.PlaceAtMe(xmarker)
	ObjectReference away = a.PlaceAtMe(xmarker)
	; away from the player: the way she came to him is open
	Actor player = Game.GetPlayer()
	float dx = a.GetPositionX() - player.GetPositionX()
	float dy = a.GetPositionY() - player.GetPositionY()
	float n = Math.Sqrt(dx * dx + dy * dy)
	If n < 1.0
		dx = Math.Sin(a.GetAngleZ())
		dy = Math.Cos(a.GetAngleZ())
		n = 1.0
	EndIf
	away.MoveTo(a, Distance() * dx / n, Distance() * dy / n, 0.0)

	Still(q, a, 0, None, "1_stand", 3.0)
	Go(q, a, 1, away, "2_walk", 200)
	Go(q, a, 2, home, "3_run", 100)
	Go(q, a, 3, away, "4_sneak_walk", 200)
	Still(q, a, 4, away, "5_sneak_stand", 4.0)
	Go(q, a, 1, home, "6_walk_back", 200)

	q.Stop()
	a.EvaluatePackage()
	home.Delete()
	away.Delete()
	PoseSnapshot.TourDone(0)
EndFunction
