#include "EventProcessor.h"
#include "ItemDisplay.h"
#include "MenuCamera.h"
#include "MenuPose.h"
#include "Settings.h"
#include "SettingsUI.h"
#include "ViewSwitchFix.h"

void InitializeLog()
{
	auto path = SKSE::log::log_directory();
	if (!path)
		SKSE::stl::report_and_fail("Failed to find standard logging directory"sv);

	*path /= fmt::format(FMT_STRING("{}.log"), Version::PROJECT);
	auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
	auto log  = std::make_shared<spdlog::logger>("global log"s, std::move(sink));

	log->set_level(spdlog::level::info);
	log->flush_on(spdlog::level::info);

	spdlog::set_default_logger(std::move(log));
	spdlog::set_pattern("%v"s);

	SKSE::log::info(FMT_STRING("{} v{}"), Version::PROJECT, Version::NAME);
}

SKSE_EXPORT constinit auto SKSEPlugin_Version = []() {
	SKSE::PluginVersionData v;
	v.PluginVersion(Version::MAJOR);
	v.PluginName("ShowPlayerInInventory");
	v.AuthorName("Ivy");
	v.UsesAddressLibrary();
	v.UsesUpdatedStructs();
	v.CompatibleVersions({ SKSE::RUNTIME_SSE_LATEST });
	return v;
}();

SKSE_PLUGIN_QUERY(const SKSE::QueryInterface* a_skse, SKSE::PluginInfo* a_info)
{
	a_info->infoVersion = SKSE::PluginInfo::kVersion;
	a_info->name        = "ShowPlayerInInventory";
	a_info->version     = Version::MAJOR;

	if (a_skse->IsEditor()) {
		logger::critical("Loaded in editor, marking as incompatible"sv);
		return false;
	}
	return true;
}

SKSE_PLUGIN_LOAD(const SKSE::LoadInterface* a_skse)
{
	InitializeLog();
	SKSE::Init(a_skse, { .log = false, .trampoline = true, .trampolineSize = 14 });

	const auto messaging = SKSE::GetMessagingInterface();
	messaging->RegisterListener([](SKSE::MessagingInterface::Message* msg) {
		switch (msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			// FUCK first, as the settings and translations come through it
			SettingsUI::Register();
			Settings::Load();
			MenuCamera::GetSingleton()->ApplyItemHiding();
			ItemDisplay::UpdateBook();  // a book read in the world before any menu opens where it would with Books
			MenuCamera::InstallHooks();
			ViewSwitchFix::Install();
			MenuPose::Install();
			EventProcessor::GetSingleton()->Register();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			MenuPose::Reset();
			break;
		case SKSE::MessagingInterface::kNewGame:
			MenuPose::Reset();
			[[fallthrough]];
		case SKSE::MessagingInterface::kPostLoadGame:
			ViewSwitchFix::Reset();
			break;
		default:
			break;
		}
	});
	return true;
}
