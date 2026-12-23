#include "Snapshot.h"

// not wrapped by REX::W32
extern "C" __declspec(dllimport) short __stdcall GetAsyncKeyState(int a_key);
extern "C" __declspec(dllimport) void* __stdcall GetForegroundWindow();
extern "C" __declspec(dllimport) unsigned long __stdcall GetWindowThreadProcessId(void* a_window, unsigned long* a_process);
extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentProcessId();

namespace PS
{
	namespace
	{
		constexpr int   kDefaultKey = 0x7B;  // F12
		constexpr float kRadius = 1000.0F;   // actors this close to the player are dumped (and the player)

		// BSSkin::Instance (1.10.163, BSSkin::Instance::LinkObject): BSTArray<NiAVObject*> bones at +0x10 (data) and
		// +0x20 (size), BSTArray<NiTransform*> of the world transforms the renderer uses at +0x28 / +0x38
		// (BSGraphics::Utility::CalculateBoneMatrices) - set also for bones of the flattened bone tree, whose node
		// pointer stays null (the CBBE *_skin bones on a vanilla skeleton)
		constexpr std::size_t kSkinBones = 0x10;
		constexpr std::size_t kSkinBoneCount = 0x20;
		constexpr std::size_t kSkinWorlds = 0x28;
		constexpr std::size_t kSkinWorldCount = 0x38;

		constexpr int kDefaultSeriesKey = 0x79;  // F10

		std::atomic<bool> g_pending{ false };
		int               g_key = kDefaultKey;
		int               g_seriesKey = kDefaultSeriesKey;
		int               g_seriesShots = 40;
		int               g_seriesInterval = 250;  // ms

		// Data\F4SE\Plugins\PoseSnapshot.ini: Key=<virtual key code, e.g. 0x7B = F12>; a series of snapshots of the coat
		// wearers: SeriesKey=<code, 0x79 = F10>, SeriesShots=<count>, SeriesInterval=<ms between them>
		void ReadSettings()
		{
			std::ifstream in("Data\\F4SE\\Plugins\\PoseSnapshot.ini");
			std::string   line;
			const std::pair<std::string_view, int*> settings[] = { { "Key="sv, &g_key }, { "SeriesKey="sv, &g_seriesKey },
				{ "SeriesShots="sv, &g_seriesShots }, { "SeriesInterval="sv, &g_seriesInterval } };
			while (std::getline(in, line)) {
				for (const auto& [name, value] : settings) {
					if (line.starts_with(name)) {
						try {
							*value = std::stoi(line.substr(name.size()), nullptr, 0);
						} catch (...) {
							logger::info("PoseSnapshot.ini: bad value '{}'"sv, line);
						}
					}
				}
			}
			g_seriesShots = std::max(g_seriesShots, 1);
			g_seriesInterval = std::max(g_seriesInterval, 50);
			logger::info("snapshot key 0x{:X}, series key 0x{:X}: {} shots every {} ms"sv, g_key, g_seriesKey, g_seriesShots,
				g_seriesInterval);
		}

		bool GameFocused()
		{
			unsigned long process = 0;
			GetWindowThreadProcessId(GetForegroundWindow(), &process);
			return process == GetCurrentProcessId();
		}

		std::string Stamp()
		{
			const auto now = std::chrono::system_clock::now();
			const auto t = std::chrono::system_clock::to_time_t(now);
			std::tm    tm{};
			localtime_s(&tm, &t);
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
			return std::format("{:04}{:02}{:02}_{:02}{:02}{:02}_{:03}"sv, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
				tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
		}

		std::string Quote(std::string_view a_text)
		{
			std::string out = "\"";
			for (const char c : a_text) {
				if (c == '"' || c == '\\') {
					out += '\\';
					out += c;
				} else if (static_cast<unsigned char>(c) < 0x20) {
					out += std::format("\\u{:04x}"sv, static_cast<unsigned char>(c));
				} else {
					out += c;
				}
			}
			return out + "\"";
		}

		// rotation rows (3 x 3), translation, scale
		std::string Transform(const RE::NiTransform& a_xf)
		{
			const auto& r = a_xf.rotate.entry;
			return std::format("[{},{},{},{},{},{},{},{},{},{},{},{},{}]"sv,
				r[0].x, r[0].y, r[0].z, r[1].x, r[1].y, r[1].z, r[2].x, r[2].y, r[2].z,
				a_xf.translate.x, a_xf.translate.y, a_xf.translate.z, a_xf.scale);
		}

		std::string FormID(const RE::TESForm* a_form)
		{
			return a_form ? std::format("\"0x{:08X}\""sv, a_form->GetFormID()) : "null"s;
		}

		template <class T>
		T At(const std::byte* a_base, std::size_t a_offset)
		{
			return *reinterpret_cast<const T*>(a_base + a_offset);
		}

		// hkArray: data pointer, int32 size
		std::span<const std::byte* const> PointerArray(const std::byte* a_base, std::size_t a_offset)
		{
			const auto data = At<const std::byte* const*>(a_base, a_offset);
			const auto size = At<std::int32_t>(a_base, a_offset + 8);
			return data && size > 0 ? std::span(data, static_cast<std::size_t>(size)) : std::span<const std::byte* const>{};
		}

		// hkVector4 array -> "[x,y,z,x,y,z,...]"
		std::string Vectors(const std::byte* a_base, std::size_t a_offset)
		{
			const auto data = At<const float*>(a_base, a_offset);
			const auto size = At<std::int32_t>(a_base, a_offset + 8);
			std::string out;
			for (std::int32_t i = 0; data && i < size; ++i) {
				out += std::format("{}{},{},{}"sv, i ? "," : "", data[4 * i], data[4 * i + 1], data[4 * i + 2]);
			}
			return "[" + out + "]";
		}

		// BSClothExtraData (1.10.163): BSTArray<hkRefPtr<hclClothInstance>> at +0x60, size +0x70 (ReleaseInstances,
		// CreateInstance). hclClothInstance (its constructor): +0x18 current state, +0x20 hkArray of
		// hclSimClothInstance*. hclSimClothInstance (hclMoveParticlesOperator::_execute_float): +0x18 hkArray of the
		// particles' current positions, +0x28 the previous ones (hkVector4)
		std::string ClothInstances(const std::byte* a_extra)
		{
			const auto data = At<const std::byte* const*>(a_extra, 0x60);
			const auto size = At<std::uint32_t>(a_extra, 0x70);
			std::string out;
			for (std::uint32_t k = 0; data && k < size; ++k) {
				const auto inst = data[k];
				if (!inst) {
					continue;
				}
				std::string sims;
				for (const auto sim : PointerArray(inst, 0x20)) {
					if (sim) {
						sims += std::format("{}{{\"pos\":{},\"prev\":{}}}"sv, sims.empty() ? "" : ",", Vectors(sim, 0x18),
							Vectors(sim, 0x28));
					}
				}
				out += std::format("{}{{\"state\":{},\"sims\":[{}]}}"sv, out.empty() ? "" : ",", At<std::uint32_t>(inst, 0x18),
					sims);
			}
			return out;
		}

		struct Dump
		{
			std::vector<const RE::NiAVObject*>                 nodes;
			std::vector<int>                                   parents;
			std::unordered_map<const RE::NiAVObject*, int>     index;
			std::vector<const RE::BSGeometry*>                 geometry;

			int Add(const RE::NiAVObject* a_object, int a_parent)
			{
				const int i = static_cast<int>(nodes.size());
				nodes.push_back(a_object);
				parents.push_back(a_parent);
				index.emplace(a_object, i);
				return i;
			}

			void Walk(RE::NiAVObject* a_object, int a_parent)
			{
				if (!a_object || index.contains(a_object)) {
					return;
				}
				const int i = Add(a_object, a_parent);
				if (const auto geom = a_object->IsGeometry()) {
					geometry.push_back(geom);
				}
				if (const auto node = a_object->IsNode()) {
					for (auto& child : node->GetRuntimeData().children) {
						Walk(child.get(), i);
					}
				}
			}

			int Find(const RE::NiAVObject* a_object)
			{
				if (!a_object) {
					return -1;
				}
				const auto it = index.find(a_object);
				return it != index.end() ? it->second : Add(a_object, -1);   // outside the tree: kept, no parent
			}
		};

		std::string DumpActor(RE::Actor* a_actor)
		{
			Dump d;
			d.Walk(a_actor->Get3D(), -1);

			// skinned geometry: the bones the game deforms it with, as node indices (-1: none - a bone of the flattened
			// bone tree), and the world transforms the renderer reads for them (null: none)
			std::string geometry;
			for (const auto geom : d.geometry) {
				std::string bones, worlds;
				const auto  skin = reinterpret_cast<const std::byte*>(geom->skinInstance.get());
				if (skin) {
					const auto data = At<const RE::NiAVObject* const*>(skin, kSkinBones);
					const auto count = At<std::uint32_t>(skin, kSkinBoneCount);
					const auto xfs = At<const RE::NiTransform* const*>(skin, kSkinWorlds);
					const auto xcount = At<std::uint32_t>(skin, kSkinWorldCount);
					for (std::uint32_t k = 0; data && k < count; ++k) {
						bones += std::format("{}{}"sv, k ? "," : "", d.Find(data[k]));
					}
					for (std::uint32_t k = 0; xfs && k < xcount; ++k) {
						worlds += std::format("{}{}"sv, k ? "," : "", xfs[k] ? Transform(*xfs[k]) : "null"s);
					}
				}
				geometry += std::format("{}{{\"node\":{},\"skinned\":{},\"bones\":[{}],\"bone_worlds\":[{}]}}"sv,
					geometry.empty() ? "" : ",", d.index.at(geom), skin ? "true" : "false", bones, worlds);
			}

			// the worn parts: their model files and the roots of their 3D
			std::string parts;
			if (const auto biped = a_actor->biped.get()) {
				for (std::size_t k = 0; k < std::to_underlying(RE::BIPED_OBJECT::kTotal); ++k) {
					const auto& o = biped->object[k];
					if (!o.partClone && !o.armorAddon) {
						continue;
					}
					parts += std::format("{}{{\"slot\":{},\"armor\":{},\"addon\":{},\"model\":{},\"node\":{}}}"sv,
						parts.empty() ? "" : ",", k, FormID(o.parent.object), FormID(o.armorAddon),
						Quote(o.part ? o.part->GetModel() : ""), o.partClone ? d.Find(o.partClone.get()) : -1);
				}
			}

			// the cloth simulations: the particles straight from Havok
			std::string cloth;
			for (std::size_t i = 0; i < d.nodes.size(); ++i) {
				const auto extra = d.nodes[i]->extra;
				if (!extra) {
					continue;
				}
				for (const auto data : *extra) {
					const auto rtti = data ? data->GetRTTI() : nullptr;
					if (rtti && std::string_view(rtti->GetName()) == "BSClothExtraData"sv) {
						cloth += std::format("{}{{\"node\":{},\"instances\":[{}]}}"sv, cloth.empty() ? "" : ",\n", i,
							ClothInstances(reinterpret_cast<const std::byte*>(data)));
					}
				}
			}

			// nodes last: geometry and parts may add bones from outside the tree
			std::string nodes;
			for (std::size_t i = 0; i < d.nodes.size(); ++i) {
				const auto obj = d.nodes[i];
				const auto rtti = obj->GetRTTI();
				nodes += std::format("{}{{\"name\":{},\"type\":{},\"parent\":{},\"flags\":{},\"local\":{},\"world\":{}}}"sv,
					i ? ",\n" : "", Quote(obj->name.c_str()), Quote(rtti ? rtti->GetName() : "?"), d.parents[i],
					obj->GetFlags(), Transform(obj->local), Transform(obj->world));
			}

			const auto base = a_actor->GetObjectReference();
			const auto file = base ? base->GetFile(0) : nullptr;
			const auto pos = a_actor->GetPosition();
			return std::format("{{\"form\":{},\"base\":{},\"base_file\":{},\"name\":{},\"pos\":[{},{},{}],\n"
			                   "\"parts\":[{}],\n\"geometry\":[{}],\n\"cloth\":[{}],\n\"nodes\":[\n{}]}}"sv,
				FormID(a_actor), FormID(base), Quote(file ? file->filename : ""), Quote(a_actor->GetDisplayFullName()),
				pos.x, pos.y, pos.z, parts, geometry, cloth, nodes);
		}

		// wears a part of WinterCoats (fo4-winter-coats): its model path starts with the WinterCoats folder
		bool WearsCoat(RE::Actor* a_actor)
		{
			constexpr std::string_view prefix = "WinterCoats\\"sv;
			const auto                 biped = a_actor->biped.get();
			for (std::size_t k = 0; biped && k < std::to_underlying(RE::BIPED_OBJECT::kTotal); ++k) {
				const auto             part = biped->object[k].part;
				const std::string_view model = part && part->GetModel() ? part->GetModel() : "";
				if (model.size() >= prefix.size() && _strnicmp(model.data(), prefix.data(), prefix.size()) == 0) {
					return true;
				}
			}
			return false;
		}

		std::filesystem::path SnapshotDir()
		{
			const auto logs = logger::log_directory();
			return logs ? *logs / "PoseSnapshot" : std::filesystem::path{};
		}

		// one snapshot into a_dir; a series (a_coatOnly) keeps only the actors in a coat and stays off the HUD, the pose
		// tour's only the actor with the FormID a_only. Returns the number of actors written (0: no file)
		std::size_t Take(const std::filesystem::path& a_dir, bool a_coatOnly, std::uint32_t a_only = 0)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || a_dir.empty()) {
				return 0;
			}
			std::vector<RE::Actor*> actors;
			if ((!a_coatOnly || WearsCoat(player)) && !a_only) {
				actors.push_back(player);
			}
			if (const auto lists = RE::ProcessLists::GetSingleton()) {
				const auto here = player->GetPosition();
				for (auto& handle : lists->highActorHandles) {
					const auto actor = handle.get();
					if (actor && actor.get() != player && actor->Get3D() && actor->GetPosition().GetDistance(here) < kRadius &&
						(!a_coatOnly || WearsCoat(actor.get())) && (!a_only || actor->GetFormID() == a_only)) {
						actors.push_back(actor.get());
					}
				}
			}
			if (actors.empty()) {
				return 0;
			}
			std::string body;
			for (const auto actor : actors) {
				body += std::format("{}{}"sv, body.empty() ? "" : ",\n", DumpActor(actor));
			}
			std::string camera = "null";
			if (const auto cam = RE::Main::WorldRootCamera()) {
				const auto& f = cam->viewFrustum;
				camera = std::format("{{\"world\":{},\"frustum\":[{},{},{},{},{},{}],\"ortho\":{}}}"sv, Transform(cam->world),
					f.left, f.right, f.top, f.bottom, f.near, f.far, f.ortho ? "true" : "false");
			}

			std::error_code error;
			std::filesystem::create_directories(a_dir, error);
			const auto    path = a_dir / std::format("snap_{}.json"sv, Stamp());
			std::ofstream out(path, std::ios::binary | std::ios::trunc);
			out << std::format("{{\"version\":1,\"camera\":{},\n\"actors\":[\n{}]}}\n"sv, camera, body);
			out.close();
			logger::info("snapshot {} ({} actors)"sv, path.string(), actors.size());
			if (!a_coatOnly) {
				RE::SendHUDMessage::ShowHUDMessage(std::format("Снимок позы: {} ({})"sv, path.filename().string(),
					actors.size()).c_str(), nullptr, false, false);
			}
			return actors.size();
		}

		void Hud(std::string a_text)
		{
			if (const auto tasks = F4SE::GetTaskInterface()) {
				tasks->AddTask([text = std::move(a_text)]() {
					RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, false, false);
				});
			}
		}

		// a series: snapshots of the coat wearers some ms apart into one folder. By hand (Shift + the series key):
		// g_seriesShots, g_seriesInterval ms apart into PoseSnapshot\series_<stamp> - press, then walk / run / sneak; the
		// keys again stop it. From the pose tour's script (SeriesStart / SeriesStop): one folder per step, quiet (the
		// script tells the steps). Runs on the poll thread, the shots themselves on the main thread one at a time
		struct Series
		{
			std::filesystem::path                 dir;
			int                                   left = 0;
			int                                   taken = 0;
			int                                   interval = 250;
			bool                                  quiet = false;
			std::uint32_t                         only = 0;   // the pose tour: only its actor (FormID)
			std::chrono::steady_clock::time_point next;
			std::atomic<int>                      written{ 0 };
			std::atomic<bool>                     nobody{ false };

			bool Active() const { return left > 0; }

			void Begin(std::filesystem::path a_dir, int a_shots, int a_interval, bool a_quiet, std::uint32_t a_only = 0)
			{
				dir = std::move(a_dir);
				left = std::max(a_shots, 1);
				interval = std::max(a_interval, 50);
				quiet = a_quiet;
				only = a_only;
				taken = 0;
				written = 0;
				nobody = false;
				next = std::chrono::steady_clock::now();
				if (!quiet) {
					Hud(std::format("Серия снимков: {} за {:.1f} с — двигайтесь"sv, left, left * interval / 1000.0));
				}
			}

			void End(bool a_stopped)
			{
				while (g_pending) {   // a queued shot still writes into dir
					std::this_thread::sleep_for(10ms);
				}
				left = 0;
				logger::info("series {}: {} of {} snapshots{}"sv, dir.string(), written.load(), taken,
					a_stopped ? " (stopped)" : "");
				if (!quiet) {
					Hud(!written ? "Серия снимков: рядом никого в пальто WinterCoats"s :
					               std::format("Серия снимков{}: {} в {}"sv, a_stopped ? " остановлена" : " готова",
									   written.load(), dir.filename().string()));
				}
			}

			void Tick(const F4SE::TaskInterface* a_tasks)
			{
				if (!Active() || std::chrono::steady_clock::now() < next) {
					return;
				}
				if (nobody && !written) {   // the first shot found no one in a coat
					End(false);
					return;
				}
				if (g_pending.exchange(true)) {
					return;
				}
				--left;
				++taken;
				// (after a stall - a loading screen, a menu - no burst of the missed shots)
				next = std::max(next + std::chrono::milliseconds(interval), std::chrono::steady_clock::now());
				a_tasks->AddTask([this]() {
					if (Take(dir, true, only)) {
						++written;
					} else {
						nobody = true;
					}
					g_pending = false;
				});
				if (!left) {
					End(false);
				}
			}
		};

		Series g_series;

		// the pose tour (the series key): PoseSnapshot.dll calls the global Papyrus function PoseSnapshotTour.Tour(),
		// the script walks the companion in a coat through the poses and asks for a series per step (the natives
		// below) into PoseSnapshot\tour_<stamp>\<step> - or, with TourItems in the ini, puts on each of those coats
		// in turn: tour_<stamp>\<n>_<coat's model>\<step>. The poll thread runs the series: the script's requests
		// wait for it here. The series key during a tour stops it after the running step
		std::atomic<bool>     g_tourActive{ false };
		std::atomic<bool>     g_tourCancel{ false };
		std::atomic<bool>     g_tourDry{ false };   // request.txt "walk": the tour's moves without the snapshots
		std::filesystem::path g_tourDir;
		std::atomic<std::uint32_t> g_tourActor{ 0 };     // the companion's FormID (TourActor)
		struct TourCoat
		{
			std::uint32_t id = 0;
			std::string   dir;     // <n>_<the female model's file name>
			std::string   label;   // the name without the ini's common start
		};
		std::vector<TourCoat> g_tourCoats;      // set on the main thread before Tour() runs, read-only after
		std::uint32_t         g_tourWorn = 0;   // the coat she wore when the tour started (put back at its end)
		std::atomic<int>      g_tourCoat{ -1 }; // the coat being walked (for the HUD)
		struct Request
		{
			std::string label;
			int         shots = 0;
			int         interval = 0;
		};
		std::mutex             g_requestLock;
		std::optional<Request> g_startRequest;
		bool                   g_stopRequest = false;
		// a tour whose script never reported back (a Papyrus error) frees the key after this long per coat
		constexpr auto                        kTourTimeout = 180s;
		std::chrono::steady_clock::time_point g_tourDeadline;

		// PoseSnapshot.ini: TourItems=<plugin>|<start of the item name>, any number of lines (as OutfitCycle.ini's
		// Items; read at each tour) -> the plugin's armors with such names, per line in FormID order
		std::vector<TourCoat> TourCoats()
		{
			std::vector<std::pair<std::string, std::string>> rules;
			std::ifstream in("Data\\F4SE\\Plugins\\PoseSnapshot.ini", std::ios::binary);
			std::string   line;
			while (std::getline(in, line)) {
				if (line.starts_with("\xEF\xBB\xBF"sv)) {
					line.erase(0, 3);
				}
				while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
					line.pop_back();
				}
				const auto bar = line.find('|');
				if (line.starts_with("TourItems="sv) && bar != std::string::npos) {
					rules.emplace_back(line.substr(10, bar - 10), line.substr(bar + 1));
				}
			}
			std::vector<TourCoat> coats;
			const auto            data = RE::TESDataHandler::GetSingleton();
			if (!data) {
				return coats;
			}
			for (const auto& [plugin, prefix] : rules) {
				std::vector<RE::TESObjectARMO*> found;
				for (const auto armor : data->GetFormArray<RE::TESObjectARMO>()) {
					const auto file = armor ? armor->GetFile(0) : nullptr;
					if (file && _stricmp(std::string(file->GetFilename()).c_str(), plugin.c_str()) == 0 &&
						RE::TESFullName::GetFullName(*armor).starts_with(prefix)) {
						found.push_back(armor);
					}
				}
				std::ranges::sort(found, {}, [](const auto* a_armor) { return a_armor->GetFormID(); });
				for (const auto armor : found) {
					if (std::ranges::any_of(coats, [&](const TourCoat& a_coat) { return a_coat.id == armor->GetFormID(); })) {
						continue;
					}
					std::string model;
					if (!armor->modelArray.empty() && armor->modelArray[0].armorAddon) {
						const auto path = armor->modelArray[0].armorAddon->bipedModel[1].GetModel();
						model = std::filesystem::path(path ? path : "").stem().string();
					}
					auto label = std::string(RE::TESFullName::GetFullName(*armor).substr(prefix.size()));
					while (label.starts_with(" "sv) || label.starts_with(","sv) || label.starts_with("·"sv)) {
						label.erase(0, label.starts_with("·"sv) ? "·"sv.size() : 1);
					}
					coats.push_back({ armor->GetFormID(),
						std::format("{}_{}"sv, coats.size() + 1, model.empty() ? std::format("{:08X}"sv, armor->GetFormID()) : model),
						label });
				}
			}
			return coats;
		}

		// the armor whose part's model is in the WinterCoats folder (the coat she wears), 0: none
		std::uint32_t WornCoat(RE::Actor* a_actor)
		{
			constexpr std::string_view prefix = "WinterCoats\\"sv;
			const auto                 biped = a_actor->biped.get();
			for (std::size_t k = 0; biped && k < std::to_underlying(RE::BIPED_OBJECT::kTotal); ++k) {
				const auto&            o = biped->object[k];
				const std::string_view model = o.part && o.part->GetModel() ? o.part->GetModel() : "";
				if (o.parent.object && model.size() >= prefix.size() &&
					_strnicmp(model.data(), prefix.data(), prefix.size()) == 0) {
					return o.parent.object->GetFormID();
				}
			}
			return 0;
		}

		// the actor in a WinterCoats coat nearest to the player (not the player) within kRadius; a_log: every high
		// actor near, in a coat or not, into the log
		RE::Actor* FindCoatWearer(bool a_log)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!player || !lists) {
				return nullptr;
			}
			const auto here = player->GetPosition();
			RE::Actor* best = nullptr;
			float      bestDistance = kRadius;
			for (auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (!actor || actor.get() == player) {
					continue;
				}
				const float d = actor->GetPosition().GetDistance(here);
				const bool  coat = actor->Get3D() && WearsCoat(actor.get());
				if (a_log && d < kRadius) {
					logger::info("  {} {:08X}: {:.0f} away, 3D {}, coat {}"sv, actor->GetDisplayFullName(),
						actor->GetFormID(), d, actor->Get3D() != nullptr, coat);
				}
				if (coat && d < bestDistance) {
					best = actor.get();
					bestDistance = d;
				}
			}
			return best;
		}

		void StartTour()
		{
			if (g_tourActive && std::chrono::steady_clock::now() > g_tourDeadline) {
				logger::info("pose tour {}: no TourDone in time, dropped"sv, g_tourDir.string());
				g_tourActive = false;
			}
			if (g_tourActive.exchange(true)) {
				if (!g_tourCancel.exchange(true)) {
					Hud("Обход поз: остановлю после этого шага"s);
				}
				return;
			}
			g_tourCancel = false;
			g_tourCoat = -1;
			g_tourDeadline = std::chrono::steady_clock::now() + kTourTimeout;
			g_tourDir = SnapshotDir() / std::format("tour_{}"sv, Stamp());
			const auto tasks = F4SE::GetTaskInterface();
			tasks->AddTask([]() {
				// the companion is looked for here, on the main thread as for a snapshot, and kept for the script's
				// TourActorID(): Tour() takes no argument - with the actor as an argument (the OG wrapper's
				// FunctionArgs, a local freed once the call is queued) the script never started (2026-10-28)
				const auto actor = FindCoatWearer(true);
				if (!actor) {
					g_tourActive = false;
					RE::SendHUDMessage::ShowHUDMessage("Обход поз: рядом никого в пальто WinterCoats", nullptr, false, false);
					return;
				}
				g_tourActor = actor->GetFormID();
				g_tourCoats = TourCoats();
				g_tourWorn = WornCoat(actor);
				g_tourDeadline = std::chrono::steady_clock::now() + kTourTimeout * std::max<std::size_t>(g_tourCoats.size(), 1);
				for (const auto& coat : g_tourCoats) {
					logger::info("  tour coat {:08X} {} ({})"sv, coat.id, coat.dir, coat.label);
				}
				logger::info("  worn now {:08X}"sv, g_tourWorn);
				const auto game = RE::GameVM::GetSingleton();
				const auto vm = game ? game->GetVM().get() : nullptr;
				const bool ok = vm && Papyrus::detail::DispatchStaticCall(vm, RE::BSFixedString("PoseSnapshotTour"),
				                                                          RE::BSFixedString("Tour"),
				                                                          RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
				logger::info("pose tour {}: {}"sv, g_tourDir.string(), ok ? "started" : "no PoseSnapshotTour.pex?");
				if (!ok) {
					g_tourActive = false;
					RE::SendHUDMessage::ShowHUDMessage("Обход поз: нет скрипта PoseSnapshotTour", nullptr, false, false);
					return;
				}
				RE::SendHUDMessage::ShowHUDMessage((g_tourCoats.empty() ?
					std::format("Обход поз: {}; стойте на месте, около минуты"sv, actor->GetDisplayFullName()) :
					std::format("Обход поз: {}, пальто: {}; стойте на месте, около {} мин (F10 — остановить)"sv,
						actor->GetDisplayFullName(), g_tourCoats.size(), g_tourCoats.size())).c_str(), nullptr, false, false);
			});
		}

		// PoseSnapshot\request.txt (one word: snapshot, tour, series; deleted when taken) does what the keys do - for a
		// game in the background, driven by a script: the keys need its window focused. "walk": the tour's moves only -
		// a snapshot stops the game for 50-230 ms, and in one such frame a running leg is through the cloth (2026-12-23)
		std::string FileRequest()
		{
			static auto next = std::chrono::steady_clock::now();
			const auto  now = std::chrono::steady_clock::now();
			if (now < next) {
				return {};
			}
			next = now + 250ms;
			const auto      file = SnapshotDir() / "request.txt"sv;
			std::error_code error;
			if (!std::filesystem::exists(file, error)) {
				return {};
			}
			std::string word;
			{
				std::ifstream in(file);
				in >> word;
			}
			if (!word.empty()) {                    // (empty: still being written)
				std::filesystem::remove(file, error);
				logger::info("request.txt: {}"sv, word);
			}
			return word;
		}

		void Poll()
		{
			const auto tasks = F4SE::GetTaskInterface();
			bool       was = false, seriesWas = false;
			for (;;) {
				std::this_thread::sleep_for(10ms);
				const bool focused = GameFocused();
				const auto request = FileRequest();
				const bool byHand = request == "series"sv;
				const bool down = ((GetAsyncKeyState(g_key) & 0x8000) != 0 && focused) || request == "snapshot"sv;
				if (down && !was && tasks && !g_pending.exchange(true)) {
					tasks->AddTask([]() {
						Take(SnapshotDir(), false);
						g_pending = false;
					});
				}
				was = down;
				const bool seriesDown = ((GetAsyncKeyState(g_seriesKey) & 0x8000) != 0 && focused) || request == "tour"sv || request == "walk"sv || byHand;
				if (seriesDown && !seriesWas && tasks) {
					if (g_series.Active() && !g_tourActive) {
						g_series.End(true);
					} else if (byHand || (request.empty() && (GetAsyncKeyState(0x10) & 0x8000) != 0)) {          // VK_SHIFT: the series by hand
						if (!g_tourActive) {
							g_series.Begin(SnapshotDir() / std::format("series_{}"sv, Stamp()), g_seriesShots,
								g_seriesInterval, false);
						}
					} else {
						if (!g_tourActive) {
							g_tourDry = request == "walk"sv;
						}
						StartTour();
					}
				}
				seriesWas = seriesDown;
				{
					std::scoped_lock lock(g_requestLock);
					if (g_stopRequest) {
						g_stopRequest = false;
						if (g_series.Active()) {
							g_series.End(true);
						}
					}
					if (g_startRequest) {
						if (g_series.Active()) {
							g_series.End(true);
						}
						g_series.Begin(g_tourDir / g_startRequest->label, g_startRequest->shots, g_startRequest->interval,
							true, g_tourActor);
						g_startRequest.reset();
					}
				}
				if (tasks) {
					g_series.Tick(tasks);
				}
			}
		}

		// natives of the Papyrus script PoseSnapshot (scripts\PoseSnapshot.psc), for PoseSnapshotTour.psc. An actor goes
		// to the script as its FormID (Game.GetForm there): an RE::Actor* returned from a native reached the script as
		// None on 1.10.163 (Cait, 2026-10-28; she has her own scripts bound - CommonLibF4's PackVariable looks for or
		// makes an object of the exact type Actor), no error logged

		// the companion the DLL chose for the running tour (F10), 0: none
		std::uint32_t TourActorID(std::monostate)
		{
			const auto form = RE::TESForm::GetFormByID(g_tourActor);
			const auto actor = form ? form->As<RE::Actor>() : nullptr;
			logger::info("TourActorID: {:08X} {}"sv, g_tourActor.load(), actor ? actor->GetDisplayFullName() : "none");
			return actor ? g_tourActor.load() : 0;
		}

		// a series of a_shots snapshots a_interval ms apart into the tour's folder\a_label (a running one ends); the
		// step on the HUD (the script's strings stay ASCII: how the Papyrus compiler stores other text is not known)
		void SeriesStart(std::monostate, std::string_view a_label, std::int32_t a_shots, std::int32_t a_interval)
		{
			static const std::pair<std::string_view, std::string_view> steps[] = { { "1_stand"sv, "стоит"sv },
				{ "2_walk"sv, "идёт"sv }, { "3_run"sv, "бежит"sv }, { "4_sneak_walk"sv, "идёт крадучись"sv },
				{ "5_sneak_stand"sv, "крадётся на месте"sv }, { "6_walk_back"sv, "идёт обратно"sv } };
			const auto step = a_label.substr(a_label.find_last_of('/') + 1);   // <coat dir>/<step> on a coat tour
			const auto it = std::ranges::find_if(steps, [&](const auto& a_step) { return a_step.first == step; });
			const int  coat = g_tourCoat;
			Hud(std::format("Обход поз{}: {}"sv,
				coat >= 0 ? std::format(", пальто {} из {}"sv, coat + 1, g_tourCoats.size()) : ""s,
				it != std::end(steps) ? it->second : a_label));
			if (g_tourDry) {
				logger::info("walk: {}"sv, a_label);
				return;
			}
			std::scoped_lock lock(g_requestLock);
			g_startRequest = Request{ std::string(a_label), a_shots, a_interval };
		}

		void SeriesStop(std::monostate)
		{
			std::scoped_lock lock(g_requestLock);
			g_startRequest.reset();
			g_stopRequest = true;
		}

		// Actor::StopSneaking (1.10.163 RVA 0xD72510): if sneaking, performs the sneak action - Papyrus has only
		// StartSneaking. The actor by FormID (as TourActorID)
		void StopSneaking(std::monostate, std::uint32_t a_actorID)
		{
			const auto form = RE::TESForm::GetFormByID(a_actorID);
			if (const auto actor = form ? form->As<RE::Actor>() : nullptr) {
				using func_t = void(RE::Actor*);
				static REL::Relocation<func_t*> func{ REL::ID(564788) };
				func(actor);
				logger::info("StopSneaking {:08X}: sneaking now {}"sv, a_actorID, actor->IsSneaking());
			}
		}

		// the coats of PoseSnapshot.ini's TourItems (0: the tour walks the coat she wears)
		std::int32_t TourCoatCount(std::monostate)
		{
			return static_cast<std::int32_t>(g_tourCoats.size());
		}

		// coat a_index: its FormID / its folder in the tour's (<n>_<model>), 0 / "" past the end
		std::uint32_t TourCoat(std::monostate, std::int32_t a_index)
		{
			return a_index >= 0 && a_index < std::ssize(g_tourCoats) ? g_tourCoats[a_index].id : 0;
		}

		std::string TourCoatDir(std::monostate, std::int32_t a_index)
		{
			return a_index >= 0 && a_index < std::ssize(g_tourCoats) ? g_tourCoats[a_index].dir : ""s;
		}

		// the script puts coat a_index on: the HUD and the log say which
		void TourCoatStart(std::monostate, std::int32_t a_index)
		{
			if (a_index < 0 || a_index >= std::ssize(g_tourCoats)) {
				return;
			}
			g_tourCoat = a_index;
			const auto& coat = g_tourCoats[a_index];
			logger::info("tour coat {} of {}: {:08X} {}"sv, a_index + 1, g_tourCoats.size(), coat.id, coat.dir);
			Hud(std::format("Обход поз, пальто {} из {}: {}"sv, a_index + 1, g_tourCoats.size(), coat.label));
		}

		// the coat she wore when the tour started (FormID), 0: none
		std::uint32_t TourWornCoat(std::monostate)
		{
			return g_tourWorn;
		}

		// the series key was pressed during the tour: stop after the running step
		bool TourCancelled(std::monostate)
		{
			return g_tourCancel;
		}

		// a_result: 0 done, 1 no one in a coat near the player, 2 no PoseSnapshot.esp (the tour's quest), 3 stopped
		void TourDone(std::monostate, std::int32_t a_result)
		{
			SeriesStop({});
			logger::info("pose tour done ({}): {}"sv, a_result, g_tourDir.string());
			Hud(a_result == 1 ? "Обход поз: рядом никого в пальто WinterCoats"s :
				a_result == 2 ? "Обход поз: не включён плагин PoseSnapshot.esp"s :
				a_result == 3 ? std::format("Обход поз остановлен: {}"sv, g_tourDir.filename().string()) :
			                    std::format("Обход поз готов: {}"sv, g_tourDir.filename().string()));
			g_tourCoat = -1;
			g_tourActive = false;
		}

		void Log(std::monostate, std::string_view a_text)
		{
			logger::info("tour: {}"sv, a_text);
		}
	}

	bool RegisterPapyrus(RE::BSScript::IVirtualMachine* a_vm)
	{
		if (!a_vm) {
			return false;
		}
		constexpr auto script = "PoseSnapshot"sv;
		a_vm->BindNativeMethod(script, "TourActorID"sv, TourActorID, true);
		a_vm->BindNativeMethod(script, "SeriesStart"sv, SeriesStart, true);
		a_vm->BindNativeMethod(script, "SeriesStop"sv, SeriesStop, true);
		a_vm->BindNativeMethod(script, "StopSneaking"sv, StopSneaking, false); // main thread: an actor action
		a_vm->BindNativeMethod(script, "TourCoatCount"sv, TourCoatCount, true);
		a_vm->BindNativeMethod(script, "TourCoat"sv, TourCoat, true);
		a_vm->BindNativeMethod(script, "TourCoatDir"sv, TourCoatDir, true);
		a_vm->BindNativeMethod(script, "TourCoatStart"sv, TourCoatStart, true);
		a_vm->BindNativeMethod(script, "TourWornCoat"sv, TourWornCoat, true);
		a_vm->BindNativeMethod(script, "TourCancelled"sv, TourCancelled, true);
		a_vm->BindNativeMethod(script, "TourDone"sv, TourDone, true);
		a_vm->BindNativeMethod(script, "Log"sv, Log, true);
		return true;
	}

	void Start()
	{
		static bool started = false;
		if (started) {
			return;
		}
		started = true;
		ReadSettings();
		std::thread(Poll).detach();
	}
}
