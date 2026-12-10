#include "graphics/host_gpu/vulkanCommon.h"

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnullability-completeness"
#pragma clang diagnostic ignored "-Wunused-private-field"
#pragma clang diagnostic ignored "-Wunused-variable"
#endif

#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#include "common/assert.h"
#include "common/logging/log.h"
#include "common/profiler.h"
#include "graphics/host_gpu/graphicContext.h"

#include <algorithm>
#include <fmt/format.h>
#include <mutex>
#include <string>
#include <vector>
#include <cinttypes>

namespace Libs::Graphics {

bool GraphicContext::CreateAllocator() {
	KYTY_PROFILER_FUNCTION();
	EXIT_IF(instance == nullptr || physical_device == nullptr || device == nullptr ||
	        allocator != nullptr);

	VmaVulkanFunctions functions {};
	functions.vkGetInstanceProcAddr = VULKAN_HPP_DEFAULT_DISPATCHER.vkGetInstanceProcAddr;
	functions.vkGetDeviceProcAddr   = VULKAN_HPP_DEFAULT_DISPATCHER.vkGetDeviceProcAddr;

	VmaAllocatorCreateInfo info {};
	info.instance         = instance;
	info.physicalDevice   = physical_device;
	info.device           = device;
	info.pVulkanFunctions = &functions;
	info.vulkanApiVersion = VULKAN_TARGET_API_VERSION;
	info.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
	if (memory_budget_ext_enabled) {
		info.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
	}

	const auto result = static_cast<vk::Result>(vmaCreateAllocator(&info, &allocator));
	if (result != vk::Result::eSuccess) {
		LOGF("vmaCreateAllocator failed: %s\n", vk::to_string(result).c_str());
		return false;
	}
	return true;
}

void GraphicContext::DestroyAllocator() {
	if (allocator == nullptr) {
		return;
	}
	vmaDestroyAllocator(allocator);
	allocator = nullptr;
}

void GraphicContext::LogMemoryBudget() const {
	if (allocator == nullptr || physical_device == nullptr) {
		return;
	}

	const auto& properties = physical_device_memory_properties;
	VmaBudget   budgets[VK_MAX_MEMORY_HEAPS] {};
	vmaGetHeapBudgets(allocator, budgets);
	for (uint32_t i = 0; i < properties.memoryHeapCount; i++) {
		LOGF("VMA heap %u: usage=%" PRIu64 ", budget=%" PRIu64 ", allocation=%" PRIu64
		     ", blocks=%" PRIu64 "\n",
		     i, static_cast<uint64_t>(budgets[i].usage), static_cast<uint64_t>(budgets[i].budget),
		     static_cast<uint64_t>(budgets[i].statistics.allocationBytes),
		     static_cast<uint64_t>(budgets[i].statistics.blockBytes));
	}
}

namespace {
constexpr size_t kRecentShaders = 12;
std::mutex       g_recent_shaders_mutex;
std::string      g_recent_shaders[kRecentShaders];
size_t           g_recent_shaders_next = 0;
} // namespace

void RememberBuiltShader(const char* stage, uint64_t hash, uint64_t id) {
	std::scoped_lock lock(g_recent_shaders_mutex);
	g_recent_shaders[g_recent_shaders_next++ % kRecentShaders] =
	    fmt::format("{} 0x{:016x} (module 0x{:016x})", stage, hash, id);
}

namespace {
struct GeometryDraw {
	uint64_t hash      = 0;
	uint64_t first     = 0;
	uint64_t count     = 0;
	uint32_t groups    = 0;
	uint32_t instances = 0;
	bool     indirect  = false;
	uint32_t record_count = 0;
	bool     gpu_written  = false;
};
constexpr size_t kRecentGeometryDraws = 16;
std::mutex       g_geometry_draws_mutex;
GeometryDraw     g_geometry_draws[kRecentGeometryDraws];
size_t           g_geometry_draws_next = 0;
uint64_t         g_geometry_draws_sent = 0;
} // namespace

// A run of the same draw takes one slot, so a scene of thousands still shows what came before it.
void RememberGeometryDraw(uint64_t hash, uint32_t groups, uint32_t instances, bool indirect,
                          uint32_t record_count, bool gpu_written) {
	std::scoped_lock lock(g_geometry_draws_mutex);
	const auto       number = ++g_geometry_draws_sent;
	if (g_geometry_draws_next != 0) {
		auto& last = g_geometry_draws[(g_geometry_draws_next - 1) % kRecentGeometryDraws];
		if (last.hash == hash && last.groups == groups && last.instances == instances &&
		    last.indirect == indirect && last.record_count == record_count &&
		    last.gpu_written == gpu_written) {
			last.count++;
			return;
		}
	}
	auto& slot        = g_geometry_draws[g_geometry_draws_next++ % kRecentGeometryDraws];
	slot.hash         = hash;
	slot.first        = number;
	slot.count        = 1;
	slot.groups       = groups;
	slot.instances    = instances;
	slot.indirect     = indirect;
	slot.record_count = record_count;
	slot.gpu_written  = gpu_written;
}

std::string RecentGeometryDraws() {
	std::scoped_lock lock(g_geometry_draws_mutex);
	std::string      text;
	const auto       count = std::min(g_geometry_draws_next, kRecentGeometryDraws);
	for (size_t back = 1; back <= count; back++) {
		const auto& draw = g_geometry_draws[(g_geometry_draws_next - back) % kRecentGeometryDraws];
		if (draw.indirect) {
			text += fmt::format(
			    "  0x{:016x}: {} record(s), {}; guest memory holds {} indices x {} "
			    "instances; {} time(s) from draw {} of {}\n",
			    draw.hash, draw.groups,
			    draw.gpu_written ? "written by the game's GPU work" : "not written by GPU work",
			    draw.record_count, draw.instances, draw.count, draw.first, g_geometry_draws_sent);
		} else {
			text += fmt::format(
			    "  0x{:016x}: {} groups x {} instances; {} time(s) from draw {} of {}\n", draw.hash,
			    draw.groups, draw.instances, draw.count, draw.first, g_geometry_draws_sent);
		}
	}
	return text;
}

std::string RecentlyBuiltShaders() {
	std::scoped_lock lock(g_recent_shaders_mutex);
	std::string      text;
	const auto       count = std::min(g_recent_shaders_next, kRecentShaders);
	for (size_t back = 1; back <= count; back++) {
		text += fmt::format("  {}\n", g_recent_shaders[(g_recent_shaders_next - back) % kRecentShaders]);
	}
	return text;
}

void GraphicContext::ReportDeviceLost() const {
	const auto& device = physical_device_properties;
	std::string text   = fmt::format(
	      "--- Graphics device lost ---\nGPU: {} (vendor 0x{:04x}, device 0x{:04x}, driver 0x{:08x})\n",
	      device.deviceName.data(), device.vendorID, device.deviceID, device.driverVersion);
	if (allocator != nullptr) {
		VmaBudget budgets[VK_MAX_MEMORY_HEAPS] {};
		vmaGetHeapBudgets(allocator, budgets);
		const auto& memory = physical_device_memory_properties;
		for (uint32_t heap = 0; heap < memory.memoryHeapCount; heap++) {
			const bool device_local = static_cast<bool>(memory.memoryHeaps[heap].flags &
			                                            vk::MemoryHeapFlagBits::eDeviceLocal);
			text += fmt::format("Memory heap {} ({}): {} MB used of {} MB\n", heap,
			                    device_local ? "graphics card" : "shared",
			                    static_cast<uint64_t>(budgets[heap].usage) >> 20u,
			                    static_cast<uint64_t>(budgets[heap].budget) >> 20u);
		}
	}
	text += fmt::format("Settings: flush every {} draws, basic GPU features {}\n",
	                    Config::GetFlushDraws(), Config::BasicGpuFeaturesEnabled() ? "on" : "off");
	// What the driver itself says went wrong, where it supports VK_EXT_device_fault.
	if (device_fault_enabled && this->device != nullptr) {
		vk::DeviceFaultCountsEXT counts {};
		auto                     result = this->device.getFaultInfoEXT(&counts, nullptr);
		if (result == vk::Result::eSuccess || result == vk::Result::eIncomplete) {
			std::vector<vk::DeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
			std::vector<vk::DeviceFaultVendorInfoEXT>  vendors(counts.vendorInfoCount);
			counts.vendorBinarySize = 0; // the binary crash dump is not wanted here
			vk::DeviceFaultInfoEXT info {};
			info.pAddressInfos     = addresses.empty() ? nullptr : addresses.data();
			info.pVendorInfos      = vendors.empty() ? nullptr : vendors.data();
			info.pVendorBinaryData = nullptr;
			result                 = this->device.getFaultInfoEXT(&counts, &info);
			if (result == vk::Result::eSuccess || result == vk::Result::eIncomplete) {
				text += fmt::format("Driver fault: {}\n", info.description.data());
				for (uint32_t i = 0; i < counts.vendorInfoCount && i < vendors.size(); i++) {
					text += fmt::format("Driver detail: {} (code 0x{:x}, data 0x{:x})\n",
					                    vendors[i].description.data(), vendors[i].vendorFaultCode,
					                    vendors[i].vendorFaultData);
				}
				for (uint32_t i = 0; i < counts.addressInfoCount && i < addresses.size(); i++) {
					text += fmt::format("Fault address: {} at 0x{:x}\n",
					                    vk::to_string(addresses[i].addressType),
					                    static_cast<uint64_t>(addresses[i].reportedAddress));
				}
			}
		} else {
			text += fmt::format("Driver fault: not available ({})\n", vk::to_string(result));
		}
	} else {
		text += "Driver fault: this driver does not report fault details\n";
	}
	if (const auto shaders = RecentlyBuiltShaders(); !shaders.empty()) {
		text += "Shaders built last, newest first (MS is a geometry shader):\n" + shaders;
	}
	if (const auto draws = RecentGeometryDraws(); !draws.empty()) {
		text += "Geometry-shader draws sent last, newest first:\n" + draws;
	} else {
		text += "Geometry-shader draws sent: none\n";
	}
	Log::WriteToConsoleAndLog(text);
}

uint64_t GraphicContext::GetDeviceMemoryUsage() const {
	if (!CanReportMemoryUsage() || allocator == nullptr) {
		return 0;
	}
	VmaBudget budgets[VK_MAX_MEMORY_HEAPS] {};
	vmaGetHeapBudgets(allocator, budgets);
	const bool discrete =
	    physical_device_properties.deviceType == vk::PhysicalDeviceType::eDiscreteGpu;
	uint64_t usage = 0;
	for (uint32_t heap = 0; heap < physical_device_memory_properties.memoryHeapCount; heap++) {
		const bool device_local =
		    static_cast<bool>(physical_device_memory_properties.memoryHeaps[heap].flags &
		                      vk::MemoryHeapFlagBits::eDeviceLocal);
		if (!discrete || device_local) {
			usage += budgets[heap].usage;
		}
	}
	return usage;
}

uint32_t GraphicContext::GetHeapUsage(std::span<HeapUsage, VK_MAX_MEMORY_HEAPS> heaps) const {
	if (allocator == nullptr) {
		return 0;
	}
	VmaBudget budgets[VK_MAX_MEMORY_HEAPS] {};
	vmaGetHeapBudgets(allocator, budgets);
	const auto count = physical_device_memory_properties.memoryHeapCount;
	for (uint32_t heap = 0; heap < count; heap++) {
		const auto& properties = physical_device_memory_properties.memoryHeaps[heap];
		heaps[heap] = {.usage        = budgets[heap].usage,
		               .budget       = budgets[heap].budget,
		               .allocations  = budgets[heap].statistics.allocationCount,
		               .device_local = static_cast<bool>(properties.flags &
		                                                 vk::MemoryHeapFlagBits::eDeviceLocal)};
	}
	return count;
}

uint64_t GraphicContext::GetTotalMemoryBudget() const {
	if (allocator == nullptr) {
		return 0;
	}
	VmaBudget budgets[VK_MAX_MEMORY_HEAPS] {};
	vmaGetHeapBudgets(allocator, budgets);
	const bool discrete =
	    physical_device_properties.deviceType == vk::PhysicalDeviceType::eDiscreteGpu;
	uint64_t budget = 0;
	uint64_t local  = 0;
	uint64_t usage  = 0;
	for (uint32_t heap = 0; heap < physical_device_memory_properties.memoryHeapCount; heap++) {
		const auto& properties = physical_device_memory_properties.memoryHeaps[heap];
		const bool  device_local =
		    static_cast<bool>(properties.flags & vk::MemoryHeapFlagBits::eDeviceLocal);
		if (device_local) {
			local += properties.size;
		}
		if (!discrete || device_local) {
			budget += CanReportMemoryUsage() ? budgets[heap].budget : properties.size;
			usage += CanReportMemoryUsage() ? budgets[heap].usage : 0;
		}
	}
	if (discrete) {
		return budget - std::min<uint64_t>(budget / 8, 1024ull * 1024 * 1024);
	}
	constexpr uint64_t system_reserve = 8ull * 1024 * 1024 * 1024;
	const auto         available      = budget > usage ? budget - usage : uint64_t {0};
	return std::max(local, available > system_reserve ? available - system_reserve : uint64_t {0});
}

bool GraphicContext::CreateImage(const vk::ImageCreateInfo& image_info, VulkanImage& image) {
	KYTY_PROFILER_FUNCTION();
	EXIT_IF(allocator == nullptr || image.image != nullptr || image.allocation != nullptr);

	VmaAllocationCreateInfo alloc_info {};
	alloc_info.flags = VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT;
	alloc_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

	vk::Image::CType native_image = VK_NULL_HANDLE;
	const auto        result       = static_cast<vk::Result>(
	    vmaCreateImage(allocator, static_cast<const vk::ImageCreateInfo::NativeType*>(image_info),
	                   &alloc_info, &native_image, &image.allocation, nullptr));
	image.image = native_image;
	if (result != vk::Result::eSuccess) {
		LogMemoryBudget();
		return false;
	}

	image.format     = image_info.format;
	image.image_type = image_info.imageType;
	image.extent     = image_info.extent;
	image.layers     = image_info.arrayLayers;
	image.mip_levels = image_info.mipLevels;
	image.samples    = static_cast<uint32_t>(image_info.samples);
	image.usage      = image_info.usage;
	image.flags      = image_info.flags;
	image.state      = {.layout = image_info.initialLayout};
	image.subresource_states.clear();

	return true;
}

void GraphicContext::DeleteImage(VulkanImage& image) {
	KYTY_PROFILER_FUNCTION();
	EXIT_IF(allocator == nullptr || image.image == nullptr || image.allocation == nullptr);

	vmaDestroyImage(allocator, image.image, image.allocation);
	image.image      = nullptr;
	image.allocation = nullptr;
}

} // namespace Libs::Graphics
