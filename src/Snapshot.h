#pragma once

namespace PS
{
	// starts the hotkey poll (once): the key -> a snapshot on the game's main thread
	void Start();

	// the natives of the Papyrus script PoseSnapshot (the pose tour's script PoseSnapshotTour calls them)
	bool RegisterPapyrus(RE::BSScript::IVirtualMachine* a_vm);
}
