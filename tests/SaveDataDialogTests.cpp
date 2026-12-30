#include "libs/dialog.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace Loader::Timer {
double GetTimeMs() {
	return 0.0;
}
} // namespace Loader::Timer

namespace {
namespace Save = Libs::Dialog::SaveDataDialog;

struct BaseParam {
	uint64_t size;
	uint8_t  reserved[36];
	uint32_t magic;
};

struct Items {
	int32_t     user_id;
	uint32_t    pad0;
	const void* title_id;
	const void* dir_names;
	uint32_t    dir_names_num;
	uint32_t    pad1;
	const void* new_item;
	int32_t     focus_pos;
	uint32_t    pad2;
	const void* focus_dir_name;
	int32_t     item_style;
	uint8_t     reserved[36];
};

struct UserMessage {
	int32_t     button_type;
	int32_t     message_type;
	const char* message;
	uint8_t     reserved[32];
};

struct Param {
	BaseParam    base;
	int32_t      size;
	int32_t      mode;
	int32_t      display_type;
	uint32_t     pad0;
	void*        animation;
	Items*       items;
	UserMessage* user_message;
	void*        system_message;
	void*        error_code;
	void*        progress_bar;
	void*        user_data;
	void*        option;
	void*        wizard;
	uint8_t      reserved[16];
};

static_assert(sizeof(BaseParam) == 48);
static_assert(sizeof(Items) == 96);
static_assert(sizeof(Param) == 152);
static_assert(offsetof(Param, items) == 72);
static_assert(offsetof(Param, user_data) == 112);

bool CheckLatestStatus(const char* stage) {
	const int updated = Save::SaveDataDialogUpdateStatus();
	const int current = Save::SaveDataDialogGetStatus();
	if (updated != current) {
		std::fprintf(stderr,
		             "SaveDataDialogTests: %s: UpdateStatus returned %d but the current "
		             "status is %d\n",
		             stage, updated, current);
		return false;
	}
	return true;
}

bool CheckStatus(int actual, int expected, const char* stage) {
	if (actual != expected) {
		std::fprintf(stderr, "SaveDataDialogTests: %s: expected %d, got %d\n", stage, expected,
		             actual);
		return false;
	}
	return true;
}

bool TestRunningThenFinished(Param& param) {
	bool passed = CheckStatus(Save::SaveDataDialogOpen(&param), 0, "Open");
	for (int poll = 0; poll < 3; ++poll) {
		passed =
		    CheckStatus(Save::SaveDataDialogGetStatus(), 2, "peek before first update") && passed;
	}
	passed = CheckStatus(Save::SaveDataDialogUpdateStatus(), 2, "first update") && passed;
	for (int poll = 0; poll < 3; ++poll) {
		passed =
		    CheckStatus(Save::SaveDataDialogGetStatus(), 2, "peek after first update") && passed;
	}
	passed = CheckStatus(Save::SaveDataDialogUpdateStatus(), 3, "second update") && passed;
	passed = CheckStatus(Save::SaveDataDialogGetStatus(), 3, "finished peek") && passed;
	passed = CheckStatus(Save::SaveDataDialogUpdateStatus(), 3, "finished update") && passed;
	return passed;
}

bool TestCloseAndReset(Param& param) {
	bool passed = CheckStatus(Save::SaveDataDialogOpen(&param), 0, "Open before Close");
	passed =
	    CheckStatus(Save::SaveDataDialogClose(nullptr), 0, "Close before first poll") && passed;
	passed = CheckStatus(Save::SaveDataDialogUpdateStatus(), 3, "poll after Close") && passed;
	passed = CheckStatus(Save::SaveDataDialogGetStatus(), 3, "peek after Close") && passed;
	passed = TestRunningThenFinished(param) && passed;

	passed = CheckStatus(Save::SaveDataDialogOpen(&param), 0, "Open before Terminate") && passed;
	passed = CheckStatus(Save::SaveDataDialogUpdateStatus(), 2, "poll before Terminate") && passed;
	passed = CheckStatus(Save::SaveDataDialogTerminate(), 0, "Terminate while running") && passed;
	passed = CheckStatus(Save::SaveDataDialogGetStatus(), 0, "peek after Terminate") && passed;
	passed = CheckStatus(Save::SaveDataDialogUpdateStatus(), 0, "poll after Terminate") && passed;
	passed = CheckStatus(Save::SaveDataDialogInitialize(), 0, "reinitialize") && passed;
	passed = CheckStatus(Save::SaveDataDialogUpdateStatus(), 1, "initialized update") && passed;
	passed = TestRunningThenFinished(param) && passed;
	return passed;
}
} // namespace

struct MsgText {
	int32_t     type = 0;
	uint32_t    pad0 = 0;
	const char* msg  = nullptr;
	uint8_t     reserved[64] {};
};

struct MsgParam {
	uint8_t  base[48] {};
	uint64_t size           = 136;
	int32_t  mode           = 0;
	uint32_t pad0           = 0;
	void*    user_msg_param = nullptr;
	void*    prog_bar_param = nullptr;
	void*    sys_msg_param  = nullptr;
	int32_t  user_id        = 0;
	uint8_t  reserved[40] {};
	uint32_t pad1 = 0;
};

static_assert(sizeof(MsgParam) == 136);

// A question is answered at once; "please wait" and a progress bar stay until
// the game closes them.
bool TestMessages() {
	namespace Msg = Libs::Dialog::MsgDialog;

	bool    passed = CheckStatus(Msg::MsgDialogInitialize(), 0, "message Initialize");
	MsgText text;
	text.msg       = "Load the saved data?\nIt was made by an older version.";
	int32_t number = 4;
	struct {
		int32_t mode;
		int32_t type;
		bool    waits;
	} const cases[] = {{1, 0, false}, {1, 1, false}, {1, 5, true}, {1, 6, true},
	                   {1, 9, false}, {2, 0, true},  {2, 1, true}, {3, 4, false}};
	for (const auto& c: cases) {
		MsgParam param;
		param.mode = c.mode;
		text.type  = c.type;
		(c.mode == 1   ? param.user_msg_param
		 : c.mode == 2 ? param.prog_bar_param
		               : param.sys_msg_param) =
		    c.mode == 3 ? static_cast<void*>(&number) : static_cast<void*>(&text);
		passed = CheckStatus(Msg::MsgDialogOpen(&param), 0, "message Open") && passed;
		for (int poll = 0; poll < 3; ++poll) {
			passed =
			    CheckStatus(Msg::MsgDialogUpdateStatus(), c.waits ? 2 : 3, "message") && passed;
			passed =
			    CheckStatus(Msg::MsgDialogGetStatus(), c.waits ? 2 : 3, "message peek") && passed;
		}
		if (c.mode == 2) {
			Msg::MsgDialogProgressBarSetMsg(0, "Copying");
			Msg::MsgDialogProgressBarSetValue(0, 50);
			Msg::MsgDialogProgressBarInc(0, 10);
		}
		passed = CheckStatus(Msg::MsgDialogClose(), 0, "message Close") && passed;
		passed = CheckStatus(Msg::MsgDialogUpdateStatus(), 3, "closed message") && passed;
		int32_t result[11] = {-1, -1, -1};
		Msg::MsgDialogGetResult(result);
		passed = CheckStatus(result[0], c.mode, "result mode") && passed;
		passed = CheckStatus(result[1], 0, "result") && passed;
		passed = CheckStatus(result[2], 1, "result button") && passed;
	}
	// A null text or a null part is not read.
	MsgParam empty;
	for (empty.mode = 0; empty.mode <= 4; ++empty.mode) {
		passed = CheckStatus(Msg::MsgDialogOpen(&empty), 0, "empty message") && passed;
		passed = CheckStatus(Msg::MsgDialogUpdateStatus(), 3, "empty message status") && passed;
	}
	text.msg             = nullptr;
	empty.mode           = 1;
	empty.user_msg_param = &text;
	passed = CheckStatus(Msg::MsgDialogOpen(&empty), 0, "message without text") && passed;
	Msg::MsgDialogProgressBarSetMsg(0, nullptr);
	Msg::MsgDialogTerminate();
	return CheckStatus(Msg::MsgDialogUpdateStatus(), 0, "terminated message") && passed;
}

int main(int argc, char** argv) {
	const bool consistency_only = argc == 2 && std::strcmp(argv[1], "--consistency-only") == 0;
	if (argc != 1 && !consistency_only) {
		std::fprintf(stderr, "usage: SaveDataDialogTests [--consistency-only]\n");
		return 2;
	}
	Items items {};
	items.user_id       = 1000;
	items.dir_names_num = 1; // No save-data information is displayed with a null dir_names.
	UserMessage message {};
	message.message = "Status polling";
	Param param {};
	param.base.size = sizeof(BaseParam);
	param.base.magic =
	    static_cast<uint32_t>(0xc0d1a109u + reinterpret_cast<uintptr_t>(&param.base));
	param.size         = sizeof(Param);
	param.mode         = 2; // USER_MSG
	param.display_type = 1; // SAVE
	param.items        = &items;
	param.user_message = &message;

	if (Libs::Dialog::CommonDialog::CommonDialogInitialize() != 0 ||
	    Save::SaveDataDialogInitialize() != 0) {
		return 2;
	}
	bool passed = CheckLatestStatus("initialized");
	if (Save::SaveDataDialogOpen(&param) != 0) {
		return 2;
	}
	passed = CheckLatestStatus("first poll after Open") && passed;
	passed = CheckLatestStatus("second poll after Open") && passed;
	if (!consistency_only) {
		passed = TestRunningThenFinished(param) && passed;
		passed = TestCloseAndReset(param) && passed;
		passed = TestMessages() && passed;
	}
	Save::SaveDataDialogTerminate();
	passed = CheckLatestStatus("terminated") && passed;
	return passed ? 0 : 1;
}
