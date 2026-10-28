Scriptname PoseSnapshotTour Hidden
{The pose tour: PoseSnapshot.dll calls Tour() on F10. The companion in a WinterCoats coat stands, walks away from the
player, runs back, walks away sneaking, sneaks on the spot (the kneel) and walks back, a snapshot series per step
(PoseSnapshot\tour_<stamp>\<step>) - the poses for fitting the coat's cloth. The player stands still meanwhile.
With TourItems in PoseSnapshot.ini she puts on each of those coats in turn and walks it (tour_<stamp>\<n>_<coat>\<step>),
then her own coat again; F10 during the tour stops it after the running step.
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

; out of every role alias except aiKeep (0: all) - her own packages again
Function ClearRoles(Quest akQuest, int aiKeep) global
	int i = 1
	While i <= 4
		If i != aiKeep
			Role(akQuest, i).Clear()
		EndIf
		i += 1
	EndWhile
EndFunction

; she takes the role aiRole (its package) towards akDest; the aliases, the quest and her package into the log, the AI
; reset once when her package is not the role's: a companion given a command ("go there", CommandMode_Travel) keeps
; it - EvaluatePackage without the reset is blocked then (AIProcess::QBlockPackageEvalForCompanionCommand). The last
; role goes only after she is in the new one: in between her follow package took her back towards the player
; (2026-10-28, the sneak on the spot became a sneak-run of 360 units)
ReferenceAlias Function Assign(Quest akQuest, Actor akActor, int aiRole, ObjectReference akDest, string asStep) global
	ReferenceAlias target = Role(akQuest, 0)
	ReferenceAlias r = Role(akQuest, aiRole)
	target.ForceRefTo(akDest)
	r.ForceRefTo(akActor)
	ClearRoles(akQuest, aiRole)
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

; she takes a role (its package) towards akDest while a series runs, until she is there or 30 s (she keeps the role:
; the next step's Assign takes it away)
Function Go(Quest akQuest, Actor akActor, int aiRole, ObjectReference akDest, string asStep, int aiInterval) global
	Assign(akQuest, akActor, aiRole, akDest, asStep)
	PoseSnapshot.SeriesStart(asStep, 300, aiInterval)
	float t0 = Utility.GetCurrentRealTime()
	float d = akActor.GetDistance(akDest)
	While d > 80.0 && Utility.GetCurrentRealTime() - t0 < 30.0 && !PoseSnapshot.TourCancelled()
		Utility.Wait(0.25)
		d = akActor.GetDistance(akDest)
	EndWhile
	PoseSnapshot.SeriesStop()
	PoseSnapshot.Log(asStep + ": " + (Utility.GetCurrentRealTime() - t0) + " s, " + d + " from the target, sneaking " + \
		akActor.IsSneaking() + ", package " + akActor.GetCurrentPackage())
EndFunction

; a series while she stays (aiRole 0: no role - her own packages)
Function Still(Quest akQuest, Actor akActor, int aiRole, ObjectReference akDest, string asStep, float afSeconds) global
	If aiRole > 0
		Assign(akQuest, akActor, aiRole, akDest, asStep)
		Utility.Wait(1.0)
	Else
		ClearRoles(akQuest, 0)
	EndIf
	PoseSnapshot.SeriesStart(asStep, (afSeconds * 4.0) as int, 250)
	Utility.Wait(afSeconds)
	PoseSnapshot.SeriesStop()
	PoseSnapshot.Log(asStep + ": sneaking " + akActor.IsSneaking() + ", package " + akActor.GetCurrentPackage())
EndFunction

; the six steps from home, the series into asDir + <step>; False: stopped by F10
bool Function Steps(Quest akQuest, Actor akActor, ObjectReference akHome, ObjectReference akAway, string asDir) global
	Still(akQuest, akActor, 0, None, asDir + "1_stand", 3.0)
	If PoseSnapshot.TourCancelled()
		return False
	EndIf
	Go(akQuest, akActor, 1, akAway, asDir + "2_walk", 200)
	If PoseSnapshot.TourCancelled()
		return False
	EndIf
	Go(akQuest, akActor, 2, akHome, asDir + "3_run", 100)
	If PoseSnapshot.TourCancelled()
		return False
	EndIf
	Go(akQuest, akActor, 3, akAway, asDir + "4_sneak_walk", 200)
	If PoseSnapshot.TourCancelled()
		return False
	EndIf
	; she holds where she stopped (up to 80 short of akAway)
	ObjectReference here = akActor.PlaceAtMe(Game.GetForm(0x0000003B))
	Still(akQuest, akActor, 4, here, asDir + "5_sneak_stand", 4.0)
	If PoseSnapshot.TourCancelled()
		here.Delete()
		return False
	EndIf
	Go(akQuest, akActor, 1, akHome, asDir + "6_walk_back", 200)
	here.Delete()
	return !PoseSnapshot.TourCancelled()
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

	bool done = True
	int coats = PoseSnapshot.TourCoatCount()
	If coats == 0
		done = Steps(q, a, home, away, "")
	Else
		int i = 0
		While i < coats && done
			Form coat = Game.GetForm(PoseSnapshot.TourCoat(i))
			If coat
				PoseSnapshot.TourCoatStart(i)
				a.EquipItem(coat, True, True)
				Utility.Wait(3.0)                   ; the new coat's cloth settles
				done = Steps(q, a, home, away, PoseSnapshot.TourCoatDir(i) + "/")
			EndIf
			i += 1
		EndWhile
		Form worn = Game.GetForm(PoseSnapshot.TourWornCoat())
		If worn
			a.EquipItem(worn, True, True)
		EndIf
	EndIf

	q.Stop()
	a.EvaluatePackage()
	home.Delete()
	away.Delete()
	If done
		PoseSnapshot.TourDone(0)
	Else
		PoseSnapshot.TourDone(3)
	EndIf
EndFunction
