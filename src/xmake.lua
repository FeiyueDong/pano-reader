-- The formal application is a thin launcher over static modules. Each module
-- keeps its own source list and dependency declaration in buildcfg/.
includes("buildcfg/common.lua")
includes("buildcfg/pdf.lua")
includes("buildcfg/annotation.lua")
includes("buildcfg/note.lua")
includes("buildcfg/library.lua")
includes("buildcfg/reader.lua")
includes("buildcfg/app.lua")
includes("buildcfg/reader_app.lua")
