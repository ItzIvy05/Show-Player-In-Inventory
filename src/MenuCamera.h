#pragma once

#include "Settings.h"

#include "API/FUCK_Camera.h"

// FUCK's camera over the third-person camera, this side gets the player ready and puts them back
class MenuCamera : public REX::Singleton<MenuCamera>, public FUCK::ICameraClient
{
public:
	static void InstallHooks();
	static void HookMenu(std::string_view menuName);

	void        Start(std::string_view menuName);
	void        Stop();
	void        Update(float interval);
	void        RetryContainerStart();
	void        ResetCamera();
	void        ApplyFraming();
	void        SetReadingBook(bool reading);
	void        ApplyUpperBody();
	void        ApplySpellView(bool magic);
	void        ApplyStartView();
	void        ApplyAnimation();
	void        ApplyItemHiding();
	void        UpdateSpellHiding();
	static bool IsNarrowScreen();
	void        OnPerspectiveUpdate(bool firstPerson);
	void        SetCacheFrozen(bool frozen);

	[[nodiscard]] bool IsActive() const;
	[[nodiscard]] bool IsShowing(std::string_view menuName) const;
	[[nodiscard]] bool HasCamera();

	// the one shown: the player, or the follower whose inventory is open
	[[nodiscard]] RE::Actor* GetSubject() const;

private:
	// FUCK::ICameraClient
	void OnCameraUpdate(FUCK::CameraControlState& state, float interval) override;
	void OnCameraTakenOver() override;

	void SetFrozen(bool freeze);
	bool FollowApparelPreview(float interval);
	void UpdateShade(float interval);
	void RemoveShade();
	void Restart(std::string menuName);
	void RestorePerspective();
	void EnterFirstPerson(RE::PlayerCamera* camera);
	void HidePlayer();
	void ShowPlayer();

	[[nodiscard]] bool                    IsAnimatedHere(RE::Actor* actor) const;
	[[nodiscard]] std::vector<RE::Actor*> GetShown() const;

	float playerAngleX = 0.0f;
	float playerAngleZ = 0.0f;
	float endAngleZ    = 0.0f;  // turned back to as the menu closes: the heading it opened on, or the last walked in an unpaused one

	bool  pitchLevelled     = false;  // the player's look was levelled, to put back
	bool  merchantShown     = false;  // a merchant in barter, whose counter and face are left alone
	bool  hidingPlayer      = false;  // the player's kept hidden, from in front of a merchant
	bool  furnitureBase     = false;  // FUCK's controls over the furniture camera (a crafting menu), which is never left
	bool  benchFraming      = false;  // framed as at a bench, nearer the list (see GetFraming)
	float framingMargin     = 0.0f;   // and the room round it, 0 for FUCK's
	bool  benchPlaced       = false;  // a bench camera set by hand, so not framed
	float benchShiftScale   = 0.0f;   // and how far the frame shift slides it per unit, 0 when it can't
	float benchShiftPlaced  = 0.0f;   // the shifts it was placed with
	float benchShiftPlacedY = 0.0f;
	float benchShift        = 0.0f;   // and the shifts it's slid to since
	float benchShiftY       = 0.0f;
	bool  tutorialPending   = false;  // wait for initial framing updates
	bool  upperBodyForced   = false;  // framed from the waist up whatever the setting (a merchant, a desk)
	bool  upperBodyAllowed  = false;  // and whether the setting can have it here (not a dragon, Apparel Preview or a bench)
	bool  upperBodyFramed   = false;  // what the session's framing takes in now
	bool  spellView         = false;  // the magic menu's spell preview, framed from the waist up and to the side
	bool  handsReadied      = false;  // a weapon or spell out, settled (Update)
	float readiedChangeFor  = 0.0f;
	int   tutorialFrames    = 0;

	std::chrono::steady_clock::time_point lastUpdate;  // so it runs once a frame (Update)

	std::vector<RE::NiPointer<RE::NiAVObject>> hiddenParts;  // and the parts of them hidden here, to show again

	// the menu shown in, and the player shown in a merchant's place while Apparel Preview has something on them
	std::string shownMenu;

	bool  previewShowsPlayer = false;
	float previewOffFor      = 0.0f;
	bool  restarting         = false;

	// moving as the menu opened, so turned to face the camera once they've stopped (see Update)
	bool  turnOnStop = false;
	float stoppedFor = 0.0f;

	// the darkness round the menu while sneaking unseen
	bool  shadeAllowed = false; // not in barter or a follower's inventory, where it's no secret
	bool  unseen       = false;
	float shade        = 0.0f;  // 0 to 1, easing towards whether they're unseen
	float shadeCheckIn = 0.0f;  // seconds until detection is checked again

	// a follower shown in the player's place, and how they faced, to put back
	RE::ActorHandle follower;
	float           followerAngleZ = 0.0f;

	// the horse of the one shown while they ride
	RE::ActorHandle mount;

	// someone held by the one shown (carried, or riding behind them)
	struct Held
	{
		RE::ActorHandle               actor;
		bool                          animated = true;  // false for an animal another mod poses itself
		RE::NiPointer<RE::NiAVObject> carriedBy;        // what they move with: a horse's saddle, or the pelvis of whoever holds them
		RE::NiTransform               offset;           // where they are against it
	};
	std::vector<Held> held;

	// who the player's talking to, animated with the one shown in a paused menu
	RE::ActorHandle partner;
	float           worldFOV = 0.0f;

	bool                                  active             = false;
	bool                                  cachedFirstPerson  = false;
	bool                                  restoreFirstPerson = false;  // this session owes the player a return to first person
	std::optional<float>                  improvedCameraZoom;          // and it's Improved Camera's, by this zoom (see EnterFirstPerson)
	bool                                  leavingFirstPerson = false;
	std::chrono::steady_clock::time_point firstPersonAt;               // last seen in first person, outside a menu  // a switch back to third person is queued, after something went to first person while shown
	bool                                  retryContainer     = false;
	bool                                  retried            = false;  // a container's start retried, which eases in from the game's view
	bool                                  cacheFrozen        = false;
	bool                                  playerFrozen       = false;

	bool firstPersonAfterBench = false;  // back to first person once the player's left a workbench

	// the cursor was on the item list when the mouse buttons went down, so they belong to the list
	bool mouseOnList = false;
};
