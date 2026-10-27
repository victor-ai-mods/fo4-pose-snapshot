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

		std::atomic<bool> g_pending{ false };
		int               g_key = kDefaultKey;

		// Data\F4SE\Plugins\PoseSnapshot.ini: Key=<virtual key code, e.g. 0x7B = F12>
		void ReadSettings()
		{
			std::ifstream in("Data\\F4SE\\Plugins\\PoseSnapshot.ini");
			std::string   line;
			while (std::getline(in, line)) {
				if (line.starts_with("Key=")) {
					try {
						g_key = std::stoi(line.substr(4), nullptr, 0);
					} catch (...) {
						logger::info("PoseSnapshot.ini: bad key '{}'"sv, line);
					}
				}
			}
			logger::info("snapshot key 0x{:X}"sv, g_key);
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

		void Take()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			std::vector<RE::Actor*> actors{ player };
			if (const auto lists = RE::ProcessLists::GetSingleton()) {
				const auto here = player->GetPosition();
				for (auto& handle : lists->highActorHandles) {
					const auto actor = handle.get();
					if (actor && actor.get() != player && actor->Get3D() && actor->GetPosition().GetDistance(here) < kRadius) {
						actors.push_back(actor.get());
					}
				}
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

			const auto logs = logger::log_directory();
			if (!logs) {
				return;
			}
			const auto            dir = *logs / "PoseSnapshot";
			std::error_code       error;
			std::filesystem::create_directories(dir, error);
			const auto            path = dir / std::format("snap_{}.json"sv, Stamp());
			std::ofstream         out(path, std::ios::binary | std::ios::trunc);
			out << std::format("{{\"version\":1,\"camera\":{},\n\"actors\":[\n{}]}}\n"sv, camera, body);
			out.close();
			logger::info("snapshot {} ({} actors)"sv, path.string(), actors.size());
			RE::SendHUDMessage::ShowHUDMessage(std::format("Снимок позы: {} ({})"sv, path.filename().string(),
				actors.size()).c_str(), nullptr, false, false);
		}

		void Poll()
		{
			const auto tasks = F4SE::GetTaskInterface();
			bool       was = false;
			for (;;) {
				std::this_thread::sleep_for(30ms);
				const bool down = (GetAsyncKeyState(g_key) & 0x8000) != 0 && GameFocused();
				if (down && !was && tasks && !g_pending.exchange(true)) {
					tasks->AddTask([]() {
						Take();
						g_pending = false;
					});
				}
				was = down;
			}
		}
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
