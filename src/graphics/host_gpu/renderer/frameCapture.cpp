#include "graphics/host_gpu/renderer/frameCapture.h"

#include "common/assert.h"
#include "common/emulatorConfig.h"
#include "common/file.h"
#include "common/logging/log.h"
#include "common/stringUtils.h"
#include "graphics/host_gpu/renderer/pipeline/descriptors.h"
#include "graphics/host_gpu/renderer/renderContext.h"
#include "graphics/presentation/systemOverlay.h"
#include "graphics/shader/recompiler/ir/ShaderIR.h"
#include "kytyGitVersion.h"
#include "loader/systemContent.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>

// Every translation unit that writes pictures has its own copy, as libPngEnc and libJpegEnc do.
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace Libs::Graphics {

namespace {

constexpr uint32_t SlotBytes = 480u * 480u * 8u;

std::mutex               g_notes_mutex;
std::vector<std::string> g_notes;
std::vector<uint64_t>    g_forgotten;

uint32_t Crc32(std::span<const uint8_t> data) {
	static const auto table = [] {
		std::array<uint32_t, 256> result {};
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t value = i;
			for (uint32_t bit = 0; bit < 8; bit++) {
				value = (value >> 1u) ^ ((value & 1u) != 0 ? 0xedb88320u : 0u);
			}
			result[i] = value;
		}
		return result;
	}();
	uint32_t crc = 0xffffffffu;
	for (const auto byte: data) {
		crc = table[(crc ^ byte) & 0xffu] ^ (crc >> 8u);
	}
	return ~crc;
}

template <typename T> void Put(std::vector<uint8_t>& out, T value) {
	for (size_t i = 0; i < sizeof(T); i++) {
		out.push_back(static_cast<uint8_t>(value >> (i * 8u)));
	}
}

float HalfToFloat(uint16_t half) {
	const uint32_t sign     = (half & 0x8000u) << 16u;
	const uint32_t exponent = (half >> 10u) & 0x1fu;
	const uint32_t mantissa = half & 0x3ffu;
	if (exponent == 0) {
		const auto value = std::ldexp(static_cast<float>(mantissa), -24);
		return sign != 0 ? -value : value;
	}
	return std::bit_cast<float>(
	    sign | (exponent == 31 ? 0x7f800000u : (exponent + 112u) << 23u) | (mantissa << 13u));
}

struct TileSummary {
	std::array<uint32_t, 2> tiles {};
	std::array<uint32_t, 2> empty {};
	std::array<double, 2>   sum {};

	// One of the two colors of a checkerboard is much emptier or darker than the other.
	[[nodiscard]] bool Suspect() const {
		if (tiles[0] < 4 || tiles[1] < 4) {
			return false;
		}
		const std::array empties {static_cast<double>(empty[0]) / tiles[0],
		                          static_cast<double>(empty[1]) / tiles[1]};
		const std::array means {sum[0] / tiles[0], sum[1] / tiles[1]};
		return std::abs(empties[0] - empties[1]) > 0.3 ||
		       std::max(means[0], means[1]) > 4.0 * std::min(means[0], means[1]) + 1e-6;
	}
	[[nodiscard]] std::string Text() const {
		return fmt::format("empty {}/{} : {}/{}, mean {:.4g} : {:.4g}", empty[0], tiles[0],
		                   empty[1], tiles[1], tiles[0] != 0 ? sum[0] / tiles[0] : 0.0,
		                   tiles[1] != 0 ? sum[1] / tiles[1] : 0.0);
	}
};

// Compares the two colors of the checkerboard of tile_width x tile_height source texels.
TileSummary SummarizeTiles(std::span<const std::array<float, 4>> texels, uint32_t width,
                           uint32_t height, float tile_width, float tile_height) {
	TileSummary result;
	if (tile_width < 3.0f || tile_height < 3.0f) {
		return result;
	}
	const auto columns = static_cast<uint32_t>(static_cast<float>(width) / tile_width);
	const auto rows    = static_cast<uint32_t>(static_cast<float>(height) / tile_height);
	for (uint32_t row = 0; row < rows; row++) {
		for (uint32_t column = 0; column < columns; column++) {
			// The border texels can belong to the neighbor after scaling.
			const auto x0 = static_cast<uint32_t>(static_cast<float>(column) * tile_width) + 1u;
			const auto x1 = static_cast<uint32_t>(static_cast<float>(column + 1) * tile_width) - 1u;
			const auto y0 = static_cast<uint32_t>(static_cast<float>(row) * tile_height) + 1u;
			const auto y1 = static_cast<uint32_t>(static_cast<float>(row + 1) * tile_height) - 1u;
			double     sum   = 0;
			double     peak  = 0;
			uint32_t   count = 0;
			for (uint32_t y = y0; y < y1; y++) {
				for (uint32_t x = x0; x < x1; x++, count++) {
					const auto& texel = texels[y * width + x];
					const auto  value = std::abs(texel[0]) + std::abs(texel[1]) + std::abs(texel[2]);
					sum += value;
					peak = std::max<double>(peak, value);
				}
			}
			if (count == 0) {
				continue;
			}
			const auto parity = (row + column) & 1u;
			result.tiles[parity]++;
			result.empty[parity] += peak == 0.0 ? 1u : 0u;
			result.sum[parity] += sum / count;
		}
	}
	return result;
}

std::string TitleId() {
	std::string title_id;
	if (!Loader::SystemContentParamSfoGetString("TITLE_ID", &title_id) || title_id.empty() ||
	    !std::ranges::all_of(title_id, [](unsigned char c) { return std::isalnum(c) != 0; })) {
		return "game";
	}
	return title_id;
}

} // namespace

FrameCapture::FrameCapture(RenderContext& context): m_context(context) {}

FrameCapture::~FrameCapture() {
	for (auto& scratch: m_scratch) {
		if (scratch->image.image) m_context.GetGraphics().DeleteImage(scratch->image);
	}
	if (IsActive()) s_state.store(State::Idle, std::memory_order_relaxed);
}

void FrameCapture::Request() {
	auto expected = State::Idle;
	if (s_state.compare_exchange_strong(expected, State::Requested)) {
		Log::WriteToConsoleAndLog("Frame capture: requested\n");
		NotifyMessage("Frame capture", "Recording, the game pauses for a moment");
	}
}

void FrameCapture::OnGuestFlip(int buffer_index) {
	s_flips.fetch_add(1, std::memory_order_relaxed);
	Note("==== guest flip, display buffer {} ====", buffer_index);
}

void FrameCapture::AddNote(std::string line) {
	std::scoped_lock lock(g_notes_mutex);
	if (g_notes.size() < MaxLines) g_notes.push_back(std::move(line));
}

void FrameCapture::Forget(uint64_t serial) {
	if (!IsRecording()) return;
	std::scoped_lock lock(g_notes_mutex);
	g_forgotten.push_back(serial);
}

std::string FrameCapture::Describe(const Image& image) {
	const auto& info = image.info;
	auto text = fmt::format("img{} 0x{:x}+0x{:x} {}x{}", image.serial, info.data.address,
	                        info.data.size, info.extent.width, info.extent.height);
	if (info.extent.depth > 1) text += fmt::format("x{}", info.extent.depth);
	if (info.resources.levels > 1) text += fmt::format(" mips{}", info.resources.levels);
	if (info.resources.layers > 1) text += fmt::format(" layers{}", info.resources.layers);
	if (info.samples > 1) text += fmt::format(" msaa{}", info.samples);
	text += fmt::format(" fmt{}({}) tile{}", static_cast<uint32_t>(info.guest_format),
	                    vk::to_string(info.pixel_format), static_cast<uint32_t>(info.tile_mode));
	if (info.HasMetadata()) {
		text += fmt::format(" meta{}@0x{:x}", static_cast<uint32_t>(info.metadata.kind),
		                    info.metadata.range.address);
	}
	if (image.IsBufferModified()) text += " buffer-modified";
	if (image.IsDefinitelyCpuDirty()) text += " cpu-dirty";
	return text;
}

void FrameCapture::DrainNotes() {
	std::scoped_lock lock(g_notes_mutex);
	for (auto& note: g_notes) {
		if (m_lines.size() < MaxLines) m_lines.push_back("    " + std::move(note));
	}
	g_notes.clear();
	for (const auto serial: g_forgotten) {
		std::erase_if(m_pending, [&](const Pending& pending) { return pending.serial == serial; });
		std::erase_if(m_written, [&](const Pending& pending) { return pending.serial == serial; });
	}
	g_forgotten.clear();
}

void FrameCapture::BeginOperation() {
	const auto state = s_state.load(std::memory_order_relaxed);
	const auto flips = s_flips.load(std::memory_order_relaxed);
	if (state == State::Requested) {
		if (!m_waiting) {
			m_waiting    = true;
			m_first_flip = flips;
		} else if (flips != m_first_flip) {
			Start();
		}
	} else if (state == State::Recording) {
		DrainNotes();
		if (flips - m_first_flip >= Flips) {
			Finish();
		} else if (m_pictures.size() + m_pending.size() > SlotCount) {
			DevelopPictures();
		}
	}
}

void FrameCapture::Start() {
	{
		std::scoped_lock lock(g_notes_mutex);
		g_notes.clear();
		g_forgotten.clear();
	}
	m_lines.clear();
	m_pending.clear();
	m_written.clear();
	m_pictures.clear();
	m_zip.clear();
	m_zip_entries.clear();
	m_first_suspect.clear();
	m_waiting       = false;
	m_operation     = 0;
	m_picture_count = 0;
	m_first_flip    = s_flips.load(std::memory_order_relaxed);
	auto& graphics  = m_context.GetGraphics();
	if (m_readback == nullptr) {
		m_readback = std::make_unique<Buffer>(graphics, m_context.GetCommandScheduler(),
		                                      MemoryUsage::Download, 0,
		                                      vk::BufferUsageFlagBits::eTransferDst,
		                                      uint64_t {SlotBytes} * SlotCount);
	}
	const auto& device = graphics.GetPhysicalDeviceProperties();
	m_lines.push_back(fmt::format("ArnaSX PS5 frame capture, {}", KYTY_BUILD_LABEL));
	m_lines.push_back(fmt::format("Title {}, GPU {} (vendor 0x{:x}, driver 0x{:x})", TitleId(),
	                              device.deviceName.data(), device.vendorID, device.driverVersion));
	m_lines.push_back(fmt::format(
	    "Options: readback linear={} tiled={} storage={}, sync raw image buffers={}, basic={}, "
	    "geometry task={}, occlusion queries={}, relaxed float={}",
	    Config::ReadbackLinearImagesEnabled(), Config::ReadbackTiledImagesEnabled(),
	    Config::ReadbackStorageImagesEnabled(), Config::SyncRawImageBuffersEnabled(),
	    Config::BasicGpuFeaturesEnabled(), Config::GeometryTaskSplitEnabled(),
	    Config::OcclusionQueriesEnabled(), Config::RelaxedShaderFloatEnabled()));
	m_lines.push_back("img<n> is one host image. R and W mark what a stage reads and writes. "
	                  "Tile figures compare the two colors of a checkerboard (even : odd).");
	m_lines.push_back({}); // The first suspect goes here.
	s_state.store(State::Recording, std::memory_order_relaxed);
}

void FrameCapture::Wrote(ImageId id, uint32_t level, uint32_t layer) {
	if (!id) return;
	const auto serial = m_context.GetTextureCache().GetImage(id).serial;
	m_written.push_back({id, serial, level, layer, m_operation + 1});
}

void FrameCapture::EndOperation(std::string line) {
	m_operation++;
	DrainNotes();
	if (m_lines.size() < MaxLines) {
		m_lines.push_back(fmt::format("#{} {}", m_operation, line));
	}
	for (const auto& written: m_written) {
		const auto found = std::ranges::find_if(m_pending, [&](const Pending& pending) {
			return pending.serial == written.serial && pending.level == written.level &&
			       pending.layer == written.layer;
		});
		if (found != m_pending.end()) {
			found->operation = m_operation;
		} else {
			m_pending.push_back(written);
		}
	}
	m_written.clear();
}

void FrameCapture::AddBindings(std::string& line, const char* stage,
                               const PreparedBindings& bindings) {
	const auto& runtime   = *bindings.runtime;
	const auto& info      = runtime.module->info.info;
	auto&       textures  = m_context.GetTextureCache();
	line += fmt::format("\n      {} 0x{:016x}", stage, runtime.module->info.shader_hash);
	for (size_t i = 0; i < bindings.images.size() && i < info.images.size(); i++) {
		const auto& binding = bindings.images[i];
		const auto& image   = info.images[i];
		const char* access  = image.written ? (image.read ? "RW" : "W") : "R";
		if (!binding.image_id) {
			line += fmt::format("\n        tex{} {} none", i, access);
			continue;
		}
		const auto& view = binding.desc.view_info;
		line += fmt::format("\n        tex{} {} {} view {} level {}+{} layer {}+{}", i, access,
		                    Describe(textures.GetImage(binding.image_id)),
		                    vk::to_string(view.format), view.base_level, view.level_count,
		                    view.base_layer, view.layer_count);
		if (image.written) {
			Wrote(binding.image_id, view.base_level, view.base_layer);
		}
	}
	for (size_t i = 0; i < bindings.buffer_sources.size() && i < info.buffers.size(); i++) {
		const auto& source = bindings.buffer_sources[i];
		if (source.size == 0) continue;
		const auto& buffer = info.buffers[i];
		line += fmt::format("\n        buf{} {} 0x{:x}+0x{:x}", i,
		                    buffer.written ? (buffer.read ? "RW" : "W") : "R", source.address,
		                    source.size);
	}
	if (info.uses_dma) line += "\n        reads memory by address";
}

vk::Format FrameCapture::PictureFormat(const Image& image) const {
	const auto format = image.backing.format;
	if (ImageAspectMask(format) & vk::ImageAspectFlagBits::eDepth) return format;
	switch (Prospero::SampledTextureNumericClass(Prospero::RemapTextureFormat(image.info.guest_format))) {
		case Prospero::TextureNumericClass::Uint: return vk::Format::eR32G32B32A32Uint;
		case Prospero::TextureNumericClass::Sint: return vk::Format::eR32G32B32A32Sint;
		default: return vk::Format::eR16G16B16A16Sfloat;
	}
}

FrameCapture::Scratch* FrameCapture::FindScratch(vk::Format format) {
	for (auto& scratch: m_scratch) {
		if (scratch->format == format) return scratch->image.image ? scratch.get() : nullptr;
	}
	auto& scratch  = *m_scratch.emplace_back(std::make_unique<Scratch>());
	scratch.format = format;
	auto&      graphics = m_context.GetGraphics();
	const auto features = graphics.GetFormatProperties(format).optimalTilingFeatures;
	if (!(features & vk::FormatFeatureFlagBits::eBlitDst) ||
	    !(features & vk::FormatFeatureFlagBits::eTransferSrc)) {
		return nullptr;
	}
	vk::ImageCreateInfo create {};
	create.imageType   = vk::ImageType::e2D;
	create.format      = format;
	create.extent      = {PictureSide, PictureSide, 1};
	create.mipLevels   = 1;
	create.arrayLayers = 1;
	create.usage       = vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst;
	return graphics.CreateImage(create, scratch.image) ? &scratch : nullptr;
}

void FrameCapture::TakePictures(std::span<const ImageId> targets) {
	auto& textures = m_context.GetTextureCache();
	std::vector<uint64_t> kept;
	for (const auto id: targets) {
		if (id) kept.push_back(textures.GetImage(id).serial);
	}
	DrainNotes();
	std::vector<Pending> later;
	for (const auto& pending: m_pending) {
		if (std::ranges::find(kept, pending.serial) != kept.end()) {
			later.push_back(pending);
		} else {
			TakePicture(pending);
		}
	}
	m_pending = std::move(later);
}

void FrameCapture::TakePicture(const Pending& pending) {
	auto&       image = m_context.GetTextureCache().GetImage(pending.id);
	const auto  what  = fmt::format("  picture of img{} after #{}", image.serial, pending.operation);
	const auto  skip  = [&](std::string_view why) {
        if (m_lines.size() < MaxLines) m_lines.push_back(fmt::format("{}: none, {}", what, why));
	};
	const auto& info   = image.info;
	const auto  extent = info.MipExtent(std::min(pending.level, info.resources.levels - 1u));
	if (image.serial != pending.serial || !image.backing.image || extent.width < 64 ||
	    extent.height < 64 || info.IsBlock()) {
		return;
	}
	if (image.backing.samples > 1) return skip("multisampled");
	if (image.backing.image_type != vk::ImageType::e2D) return skip("not a 2D image");
	if (m_picture_count >= MaxPictures) return;
	if (m_pictures.size() >= SlotCount) return skip("too many images written by one operation");
	const auto format   = PictureFormat(image);
	const auto features =
	    m_context.GetGraphics().GetFormatProperties(image.backing.format).optimalTilingFeatures;
	auto*      scratch  = features & vk::FormatFeatureFlagBits::eBlitSrc ? FindScratch(format) : nullptr;
	if (scratch == nullptr) return skip("the GPU cannot scale the format");

	// 16-byte texels leave room for a quarter of the texels in a slot.
	const bool wide = format == vk::Format::eR32G32B32A32Uint || format == vk::Format::eR32G32B32A32Sint;
	const auto side  = static_cast<float>(wide ? PictureSide / 2u : PictureSide);
	const auto scale = std::min(1.0f, side / static_cast<float>(std::max(extent.width, extent.height)));
	const auto width =
	    std::max(1u, static_cast<uint32_t>(std::lround(static_cast<float>(extent.width) * scale)));
	const auto height =
	    std::max(1u, static_cast<uint32_t>(std::lround(static_cast<float>(extent.height) * scale)));
	const auto depth  = ImageAspectMask(format) & vk::ImageAspectFlagBits::eDepth;
	const auto aspect = depth ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor;

	auto& scheduler = m_context.GetCommandScheduler();
	scheduler.EndRendering();
	const auto command = scheduler.Current().Handle();
	image.Transit(vk::ImageLayout::eTransferSrcOptimal, vk::AccessFlagBits2::eTransferRead, {},
	              command);
	const auto barrier = [&](vk::ImageLayout from, vk::ImageLayout to, vk::AccessFlags source,
	                         vk::AccessFlags destination) {
		vk::ImageMemoryBarrier value {};
		value.srcAccessMask       = source;
		value.dstAccessMask       = destination;
		value.oldLayout           = from;
		value.newLayout           = to;
		value.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		value.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		value.image               = scratch->image.image;
		value.subresourceRange    = {ImageAspectMask(format), 0, 1, 0, 1};
		command.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
		                        vk::PipelineStageFlagBits::eTransfer, {}, 0, nullptr, 0, nullptr, 1,
		                        &value);
	};
	barrier(vk::ImageLayout::eUndefined, vk::ImageLayout::eTransferDstOptimal,
	        vk::AccessFlagBits::eTransferRead, vk::AccessFlagBits::eTransferWrite);
	vk::ImageBlit blit {};
	blit.srcSubresource = {aspect, pending.level, pending.layer, 1};
	blit.srcOffsets[1]  = vk::Offset3D {static_cast<int32_t>(extent.width),
                                        static_cast<int32_t>(extent.height), 1};
	blit.dstSubresource = {aspect, 0, 0, 1};
	blit.dstOffsets[1] =
	    vk::Offset3D {static_cast<int32_t>(width), static_cast<int32_t>(height), 1};
	command.blitImage(image.backing.image, vk::ImageLayout::eTransferSrcOptimal,
	                  scratch->image.image, vk::ImageLayout::eTransferDstOptimal, 1, &blit,
	                  vk::Filter::eNearest);
	barrier(vk::ImageLayout::eTransferDstOptimal, vk::ImageLayout::eTransferSrcOptimal,
	        vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eTransferRead);
	vk::BufferImageCopy copy {};
	copy.bufferOffset     = m_pictures.size() * uint64_t {SlotBytes};
	copy.imageSubresource = {aspect, 0, 0, 1};
	copy.imageExtent      = vk::Extent3D {width, height, 1};
	command.copyImageToBuffer(scratch->image.image, vk::ImageLayout::eTransferSrcOptimal,
	                          m_readback->Handle(), 1, &copy);

	Picture picture;
	picture.name = fmt::format("{:04}_img{}{}.jpg", m_picture_count++, image.serial,
	                           pending.level != 0 || pending.layer != 0
	                               ? fmt::format("_level{}_layer{}", pending.level, pending.layer)
	                               : "");
	picture.line            = m_lines.size();
	picture.format          = format;
	picture.width           = width;
	picture.height          = height;
	picture.source_width    = extent.width;
	picture.source_height   = extent.height;
	picture.bytes_per_block = info.bytes_per_block;
	m_lines.push_back(fmt::format("{}: {} ({}x{} {})", what, picture.name, extent.width,
	                              extent.height, vk::to_string(image.backing.format)));
	m_pictures.push_back(std::move(picture));
}

void FrameCapture::DevelopPictures() {
	if (m_pictures.empty()) {
		return;
	}
	auto& scheduler = m_context.GetCommandScheduler();
	scheduler.EndRendering();
	vk::MemoryBarrier barrier {};
	barrier.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
	barrier.dstAccessMask = vk::AccessFlagBits::eHostRead;
	scheduler.Current().Handle().pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
	                                             vk::PipelineStageFlagBits::eHost, {}, 1, &barrier, 0,
	                                             nullptr, 0, nullptr);
	scheduler.Finish();
	m_readback->Invalidate(0, m_readback->Size());
	std::vector<std::array<float, 4>> texels;
	std::vector<float>                levels;
	std::vector<uint8_t>              rgb;
	std::vector<uint8_t>              encoded;
	for (size_t slot = 0; slot < m_pictures.size(); slot++) {
		const auto& picture = m_pictures[slot];
		const auto  count   = static_cast<size_t>(picture.width) * picture.height;
		const auto* data    = m_readback->Mapped().data() + slot * SlotBytes;
		const auto  load    = [&]<typename T>(size_t index) {
            T value;
            std::memcpy(&value, data + index * sizeof(T), sizeof(T));
            return value;
		};
		texels.assign(count, {});
		for (size_t i = 0; i < count; i++) {
			auto& texel = texels[i];
			switch (picture.format) {
				case vk::Format::eR16G16B16A16Sfloat:
					for (size_t c = 0; c < 4; c++) {
						texel[c] = HalfToFloat(load.template operator()<uint16_t>(i * 4 + c));
					}
					break;
				case vk::Format::eR32G32B32A32Uint:
					for (size_t c = 0; c < 4; c++) {
						texel[c] = static_cast<float>(load.template operator()<uint32_t>(i * 4 + c));
					}
					break;
				case vk::Format::eR32G32B32A32Sint:
					for (size_t c = 0; c < 4; c++) {
						texel[c] = static_cast<float>(load.template operator()<int32_t>(i * 4 + c));
					}
					break;
				case vk::Format::eD16Unorm:
				case vk::Format::eD16UnormS8Uint:
					texel[0] = static_cast<float>(load.template operator()<uint16_t>(i)) / 65535.0f;
					break;
				case vk::Format::eX8D24UnormPack32:
				case vk::Format::eD24UnormS8Uint:
					texel[0] = static_cast<float>(load.template operator()<uint32_t>(i) & 0xffffffu) /
					           16777215.0f;
					break;
				default: texel[0] = load.template operator()<float>(i); break;
			}
			if (static_cast<bool>(ImageAspectMask(picture.format) & vk::ImageAspectFlagBits::eDepth)) {
				texel[1] = texel[2] = texel[0];
			}
			for (auto& component: texel) {
				if (!std::isfinite(component)) component = 0.0f;
			}
		}
		auto low  = texels[0];
		auto high = texels[0];
		levels.clear();
		for (const auto& texel: texels) {
			for (size_t c = 0; c < 4; c++) {
				low[c]  = std::min(low[c], texel[c]);
				high[c] = std::max(high[c], texel[c]);
			}
			levels.push_back(std::max({std::abs(texel[0]), std::abs(texel[1]), std::abs(texel[2])}));
		}
		// Bright scenes and integers are scaled so that the picture shows something.
		const auto rank = levels.begin() + static_cast<std::ptrdiff_t>((levels.size() - 1) * 98 / 100);
		std::ranges::nth_element(levels, rank);
		const float white = *rank > 1.0f || (*rank > 0.0f && *rank < 0.05f) ? *rank : 1.0f;
		rgb.resize(count * 3);
		for (size_t i = 0; i < count; i++) {
			for (size_t c = 0; c < 3; c++) {
				rgb[i * 3 + c] = static_cast<uint8_t>(
				    std::clamp(std::abs(texels[i][c]) / white, 0.0f, 1.0f) * 255.0f + 0.5f);
			}
		}
		encoded.clear();
		stbi_write_jpg_to_func(
		    [](void* context, void* bytes, int size) {
			    auto& out = *static_cast<std::vector<uint8_t>*>(context);
			    out.insert(out.end(), static_cast<uint8_t*>(bytes),
			               static_cast<uint8_t*>(bytes) + size);
		    },
		    &encoded, static_cast<int>(picture.width), static_cast<int>(picture.height), 3,
		    rgb.data(), 85);
		AddFile(picture.name, encoded);

		auto& line = m_lines[picture.line];
		line += fmt::format("\n      min {:.4g} {:.4g} {:.4g} {:.4g} max {:.4g} {:.4g} {:.4g} {:.4g}",
		                    low[0], low[1], low[2], low[3], high[0], high[1], high[2], high[3]);
		if (white != 1.0f) line += fmt::format(", shown divided by {:.4g}", white);
		// 128x128 texels is a 64 KB block of a 32-bit format.
		const float scale_x = static_cast<float>(picture.width) / static_cast<float>(picture.source_width);
		const float scale_y =
		    static_cast<float>(picture.height) / static_cast<float>(picture.source_height);
		std::vector<std::pair<uint32_t, uint32_t>> sizes {{128, 128}};
		switch (picture.bytes_per_block) {
			case 1: sizes.emplace_back(256, 256); break;
			case 2: sizes.emplace_back(256, 128); break;
			case 8: sizes.emplace_back(128, 64); break;
			case 16: sizes.emplace_back(64, 64); break;
			default: break;
		}
		for (const auto& [tile_width, tile_height]: sizes) {
			const auto tiles = SummarizeTiles(texels, picture.width, picture.height,
			                                  static_cast<float>(tile_width) * scale_x,
			                                  static_cast<float>(tile_height) * scale_y);
			if (tiles.tiles[0] + tiles.tiles[1] == 0) continue;
			line += fmt::format("\n      {}x{} tiles: {}", tile_width, tile_height, tiles.Text());
			if (tiles.Suspect()) {
				line += "  <<< CHECKERBOARD";
				if (m_first_suspect.empty()) m_first_suspect = picture.name;
			}
		}
	}
	m_pictures.clear();
}

void FrameCapture::AddFile(const std::string& name, std::span<const uint8_t> data) {
	const ZipEntry entry {name, Crc32(data), static_cast<uint32_t>(data.size()),
	                      static_cast<uint32_t>(m_zip.size())};
	// A stored (uncompressed) member; the pictures are compressed already.
	Put<uint32_t>(m_zip, 0x04034b50u);
	Put<uint16_t>(m_zip, 20);
	Put<uint16_t>(m_zip, 0);
	Put<uint16_t>(m_zip, 0);
	Put<uint16_t>(m_zip, 0);
	Put<uint16_t>(m_zip, 0x21); // 1980-01-01
	Put<uint32_t>(m_zip, entry.crc);
	Put<uint32_t>(m_zip, entry.size);
	Put<uint32_t>(m_zip, entry.size);
	Put<uint16_t>(m_zip, static_cast<uint16_t>(name.size()));
	Put<uint16_t>(m_zip, 0);
	m_zip.insert(m_zip.end(), name.begin(), name.end());
	m_zip.insert(m_zip.end(), data.begin(), data.end());
	m_zip_entries.push_back(entry);
}

void FrameCapture::Finish() {
	TakePictures();
	DevelopPictures();
	s_state.store(State::Idle, std::memory_order_relaxed);
	DrainNotes();
	m_lines[4] = m_first_suspect.empty()
	                 ? "No picture has a checkerboard of empty or dark tiles."
	                 : fmt::format("First picture with a checkerboard: {}", m_first_suspect);
	std::string text;
	for (const auto& line: m_lines) {
		text += line;
		text += '\n';
	}
	AddFile("capture.txt", {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
	const auto directory = static_cast<uint32_t>(m_zip.size());
	for (const auto& entry: m_zip_entries) {
		Put<uint32_t>(m_zip, 0x02014b50u);
		Put<uint16_t>(m_zip, 20);
		Put<uint16_t>(m_zip, 20);
		Put<uint16_t>(m_zip, 0);
		Put<uint16_t>(m_zip, 0);
		Put<uint16_t>(m_zip, 0);
		Put<uint16_t>(m_zip, 0x21);
		Put<uint32_t>(m_zip, entry.crc);
		Put<uint32_t>(m_zip, entry.size);
		Put<uint32_t>(m_zip, entry.size);
		Put<uint16_t>(m_zip, static_cast<uint16_t>(entry.name.size()));
		Put<uint16_t>(m_zip, 0);
		Put<uint16_t>(m_zip, 0);
		Put<uint16_t>(m_zip, 0);
		Put<uint16_t>(m_zip, 0);
		Put<uint32_t>(m_zip, 0);
		Put<uint32_t>(m_zip, entry.offset);
		m_zip.insert(m_zip.end(), entry.name.begin(), entry.name.end());
	}
	const auto directory_size = static_cast<uint32_t>(m_zip.size()) - directory;
	Put<uint32_t>(m_zip, 0x06054b50u);
	Put<uint32_t>(m_zip, 0);
	Put<uint16_t>(m_zip, static_cast<uint16_t>(m_zip_entries.size()));
	Put<uint16_t>(m_zip, static_cast<uint16_t>(m_zip_entries.size()));
	Put<uint32_t>(m_zip, directory_size);
	Put<uint32_t>(m_zip, directory);
	Put<uint16_t>(m_zip, 0);

	const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(
	                         std::chrono::system_clock::now().time_since_epoch())
	                         .count();
	const std::filesystem::path folder("_FrameCapture");
	Common::File::CreateDirectories(folder);
	std::error_code error;
	const auto      file = std::filesystem::absolute(folder, error) /
	                  fmt::format("{}_{}.zip", TitleId(), seconds);
	Common::File output;
	uint32_t     written = 0;
	if (output.Create(file)) {
		output.Write(m_zip.data(), static_cast<uint32_t>(m_zip.size()), &written);
		output.Close();
	}
	const bool saved = written == m_zip.size();
	Log::WriteToConsoleAndLog(
	    saved ? fmt::format("Frame capture: {} operations and {} pictures saved to {} ({:.1f} MB)\n",
	                        m_operation, m_picture_count, Common::PathToString(file),
	                        static_cast<double>(m_zip.size()) / 1'000'000.0)
	          : fmt::format("Frame capture: could not write {}\n", Common::PathToString(file)));
	NotifyMessage("Frame capture",
	              saved ? "Saved: " + Common::PathToString(file.filename()) : "Could not be saved");
	if (saved) m_last_file = file;
	m_zip       = {};
	m_lines     = {};
	m_zip_entries.clear();
}

} // namespace Libs::Graphics
