// RyzenZ1Tweaks: performance and memory tuning for Skyrim SE 1.7.104 on the ROG Ally (Ryzen Z1).
// It patches no game code, so it does not overlap with Engine Fixes, Display Tweaks,
// FPS Stabilizer or Multithreaded Physics.
#include "Governor.h"
#include "MemoryMonitor.h"
#include "ProcessTuning.h"
#include "Settings.h"
#include "TextureCap.h"

namespace
{
	class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static MenuSink* Get()
		{
			static MenuSink sink;
			return &sink;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event,
			RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (!a_event) {
				return RE::BSEventNotifyControl::kContinue;
			}
			if (a_event->menuName == RE::LoadingMenu::MENU_NAME) {
				Governor::OnLoadingScreen(a_event->opening);
				if (a_event->opening) {
					MemoryMonitor::OnLoadingScreenOpened();
				} else {
					TextureCap::LogSummary("after loading screen");
				}
			} else if (a_event->menuName == RE::JournalMenu::MENU_NAME) {
				Governor::OnJournalMenu(a_event->opening);
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		// Hook the texture creation as early as the renderer's device exists, so the main menu and
		// everything after it go through the cap.
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPostLoad:
		case SKSE::MessagingInterface::kPostPostLoad:
		case SKSE::MessagingInterface::kInputLoaded:
		case SKSE::MessagingInterface::kDataLoaded:
			if (!TextureCap::TryInstall() && a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
				logger::warn("Textures: renderer device not found at data load, cap not installed");
			}
			break;
		default:
			break;
		}

		if (a_msg->type != SKSE::MessagingInterface::kDataLoaded) {
			return;
		}
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(MenuSink::Get());
		}
		Governor::Start();
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	spdlog::default_logger()->flush_on(spdlog::level::info);

	const auto runtime = REL::Module::get().version();
	logger::info("RyzenZ1Tweaks {} on Skyrim {}", PLUGIN_VERSION, runtime.string());
	if (runtime != SKSE::RUNTIME_SSE_1_7_104) {
		logger::critical("Built for Skyrim 1.7.104 only, not loading");
		return false;
	}

	Settings::Load();
	if (Settings::Get().debugLogging) {
		spdlog::default_logger()->set_level(spdlog::level::debug);
		spdlog::default_logger()->flush_on(spdlog::level::debug);
	}

	ProcessTuning::Apply();
	MemoryMonitor::Start();
	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
	return true;
}
