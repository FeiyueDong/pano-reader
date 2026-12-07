local project_src = path.join(os.projectdir(), "src")

target("pano-common")
    add_rules("qt.static")
    add_files(path.join(project_src, "common/*.cpp"))
    add_files(path.join(project_src, "common/*.h"))
    add_frameworks("QtCore")
    add_includedirs(project_src)
    set_encodings("utf-8")
    -- VERSION is read every time xmake loads the project. Recheck the template
    -- on every build; xmake only replaces the generated header if its contents change.
    local generated_dir = "$(builddir)/.gens/pano-version/$(plat)/$(arch)/$(mode)"
    set_configdir(generated_dir)
    add_includedirs(generated_dir)
    add_configfiles("../common/BuildVersion.h.in")
    set_policy("build.always_update_configfiles", true)
    set_configvar("PANO_SOURCE_HAS_GIT", os.exists(path.join(os.projectdir(), ".git")) and 1 or 0)
