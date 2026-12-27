#ifndef EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_FRAMECAPTURE_H_
#define EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_FRAMECAPTURE_H_

#include "common/common.h"
#include "graphics/host_gpu/renderer/image/image.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fmt/format.h>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Libs::Graphics {

class RenderContext;
struct PreparedBindings;

// ArnaSX: one key press (F9) writes what the GPU did during a few guest frames into one zip file:
// a line per draw, dispatch and texture-cache event, and a small picture of every image a draw or
// dispatch wrote, taken before the next one that does not write it. Broken pictures can then be
// followed back to the first image that is wrong. No game file or shader code is stored.
//
// Everything but the static functions runs with the render context's mutex held.
class FrameCapture {
public:
	explicit FrameCapture(RenderContext& context);
	~FrameCapture();
	KYTY_CLASS_NO_COPY(FrameCapture);

	// Any thread. A request starts at the first operation after the next guest flip.
	static void Request();
	static void OnGuestFlip(int buffer_index);

	[[nodiscard]] static bool IsActive() noexcept {
		return s_state.load(std::memory_order_relaxed) != State::Idle;
	}
	[[nodiscard]] static bool IsRecording() noexcept {
		return s_state.load(std::memory_order_relaxed) == State::Recording;
	}

	// Any thread: a line about something that is not a draw or dispatch.
	template <typename... Args>
	static void Note(fmt::format_string<Args...> format, Args&&... args) {
		if (IsRecording()) AddNote(fmt::format(format, std::forward<Args>(args)...));
	}
	// Any thread: the image is about to be destroyed.
	static void Forget(uint64_t serial);
	[[nodiscard]] static std::string Describe(const Image& image);

	// Starts or ends a recording. Call before an operation prepares anything: ending one waits
	// for the GPU and restarts the command buffer.
	void BeginOperation();
	// Takes the pending pictures. The images in `targets` are left for later: the operation goes
	// on writing them.
	void TakePictures(std::span<const ImageId> targets = {});
	// Appends the recorded operation; its written images become pending.
	void EndOperation(std::string line);
	void Wrote(ImageId id, uint32_t level, uint32_t layer);
	// The images and buffers a stage uses, and which of them it writes.
	void AddBindings(std::string& line, const char* stage, const PreparedBindings& bindings);

	// Where the last finished capture is.
	[[nodiscard]] const std::filesystem::path& LastFile() const noexcept { return m_last_file; }

private:
	enum class State : uint32_t { Idle, Requested, Recording };

	static constexpr uint32_t Flips       = 3;
	static constexpr uint32_t PictureSide = 480;
	static constexpr uint32_t SlotCount   = 32;
	static constexpr uint32_t MaxPictures = 900;
	static constexpr uint32_t MaxLines    = 200000;

	struct Pending {
		ImageId  id;
		uint64_t serial    = 0;
		uint32_t level     = 0;
		uint32_t layer     = 0;
		uint64_t operation = 0;
	};
	// A picture whose texels are on their way to a slot of the readback buffer.
	struct Picture {
		std::string  name;
		size_t       line = 0;
		vk::Format   format = vk::Format::eUndefined;
		uint32_t     width = 0, height = 0;
		uint32_t     source_width = 0, source_height = 0;
		uint32_t     bytes_per_block = 0;
	};
	struct Scratch {
		vk::Format  format = vk::Format::eUndefined;
		VulkanImage image;
	};
	struct ZipEntry {
		std::string name;
		uint32_t    crc = 0, size = 0, offset = 0;
	};

	static void AddNote(std::string line);

	void                     Start();
	void                     Finish();
	void                     TakePicture(const Pending& pending);
	void                     DevelopPictures();
	[[nodiscard]] Scratch*   FindScratch(vk::Format format);
	void                     DrainNotes();
	void                     AddFile(const std::string& name, std::span<const uint8_t> data);
	[[nodiscard]] vk::Format PictureFormat(const Image& image) const;

	static inline std::atomic<State>    s_state {State::Idle};
	static inline std::atomic<uint32_t> s_flips {0};

	RenderContext&                        m_context;
	bool                                  m_waiting    = false; // For the flip a request starts at.
	uint32_t                              m_first_flip = 0;
	uint64_t                              m_operation  = 0;
	uint32_t                              m_picture_count = 0;
	std::string                           m_first_suspect;
	std::vector<std::string>              m_lines;
	std::vector<Pending>                  m_pending;
	std::vector<Pending>                  m_written; // By the operation being recorded.
	std::vector<Picture>                  m_pictures;
	std::vector<std::unique_ptr<Scratch>> m_scratch;
	std::unique_ptr<Buffer>               m_readback;
	std::vector<uint8_t>                  m_zip;
	std::vector<ZipEntry>                 m_zip_entries;
	std::filesystem::path                 m_last_file;
};

} // namespace Libs::Graphics

#endif // EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_FRAMECAPTURE_H_
