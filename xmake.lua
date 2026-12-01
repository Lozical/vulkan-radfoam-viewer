add_rules("mode.debug", "mode.release")
if is_plat("windows") then
    add_requires("glfw", "glm", "vulkansdk")
end

target("radfoam-vulkan-viewer")
    set_languages("c++20")
    set_kind("binary")
    set_rundir("$(projectdir)")
    if is_plat("windows") then
        add_packages("glfw", "glm", "vulkansdk")
    else
        add_syslinks("glfw", "vulkan")
    end
    add_defines("GLFW_INCLUDE_NONE", "NOMINMAX")
    add_includedirs("lib")
    add_files("main.cpp", "src/*.cpp")

    before_build(function ()
        import("lib.detect.find_tool")
        local sdk = os.getenv("VULKAN_SDK")
        local paths = sdk and {path.join(sdk, "Bin"), path.join(sdk, "bin")} or {}
        local validator = assert(find_tool("glslangValidator", {paths = paths}),
                                 "Install glslangValidator or set VULKAN_SDK")
        local output = path.join("src", "shader", "spv")
        os.mkdir(output)
        for _, source in ipairs(os.files("src/shader/*.comp")) do
            os.vrunv(validator.program, {"-V", source, "-o", path.join(output, path.filename(source) .. ".spv")})
        end
    end)
