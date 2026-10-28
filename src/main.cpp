#include "Version.h"

#include "Snapshot.h"

namespace
{
	void OnF4SEMessage(F4SE::MessagingInterface::Message* a_msg)
	{
		if (a_msg->type == F4SE::MessagingInterface::kGameDataReady) {
			PS::Start();
		}
	}
}

extern "C" DLLEXPORT constinit auto F4SEPlugin_Version = []() noexcept {
	F4SE::PluginVersionData data{};
	data.PluginName(Version::NAME);
	data.PluginVersion({ Version::MAJOR, Version::MINOR, Version::PATCH, 0 });
	data.AuthorName("victor-ai-mods"sv);
	data.UsesAddressLibrary(true);
	data.UsesSigScanning(false);
	data.IsLayoutDependent(true);
	data.HasNoStructUse(false);
	data.CompatibleVersions({ F4SE::RUNTIME_1_10_163 });
	return data;
}();

// Old-gen F4SE (0.6.x) calls Query. Only 1.10.163: the BSSkin::Instance offsets in Snapshot.cpp are from its
// disassembly.
extern "C" DLLEXPORT bool F4SEAPI F4SEPlugin_Query(const F4SE::QueryInterface* a_f4se, F4SE::PluginInfo* a_info)
{
	a_info->infoVersion = F4SE::PluginInfo::kVersion;
	a_info->name = Version::NAME.data();
	a_info->version = Version::MAJOR;

	if (a_f4se->IsEditor()) {
		return false;
	}
	return a_f4se->RuntimeVersion() == F4SE::RUNTIME_1_10_163;
}

extern "C" DLLEXPORT bool F4SEAPI F4SEPlugin_Load(const F4SE::LoadInterface* a_f4se)
{
	F4SE::Init(a_f4se);
	logger::info("game runtime {}, F4SE {}"sv, a_f4se->RuntimeVersion().string(), a_f4se->F4SEVersion().string());

	if (a_f4se->RuntimeVersion() != F4SE::RUNTIME_1_10_163) {
		logger::info("not 1.10.163: snapshots stay off"sv);
		return true;
	}
	if (const auto messaging = F4SE::GetMessagingInterface()) {
		messaging->RegisterListener(OnF4SEMessage);
	}
	if (const auto papyrus = F4SE::GetPapyrusInterface()) {
		papyrus->Register(PS::RegisterPapyrus);
	}
	return true;
}
