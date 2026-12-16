// unit-test-downstream-args-composition.cpp

#include "core/slang-list.h"
#include "core/slang-string.h"
#include "slang-com-ptr.h"
#include "slang.h"
#include "unit-test/slang-unit-test.h"

using namespace Slang;

// These tests check that `DownstreamArgs` given for one downstream tool at several levels all
// reach that tool. An application can give such arguments in the `SessionDesc`, in a `TargetDesc`
// and at link time through `linkWithOptions`, and Slang merges the levels into the option set it
// compiles each target with. A more specific level that names the same tool adds its arguments
// after those of the less specific levels; it does not replace them.
//
// The tests compile tests/downstream/downstream-args-composition.slang through the public API.
// The SPIR-V tests need no GPU: they pass flags to `spirv-opt`, which Slang always bundles.

namespace
{

slang::CompilerOptionEntry makeDownstreamArgs(const char* tool, const char* args)
{
    slang::CompilerOptionEntry entry = {};
    entry.name = slang::CompilerOptionName::DownstreamArgs;
    entry.value.kind = slang::CompilerOptionValueKind::String;
    entry.value.stringValue0 = tool;
    entry.value.stringValue1 = args;
    return entry;
}

// The compiler options an application can give at each of the three levels.
struct OptionLevels
{
    List<slang::CompilerOptionEntry> session;
    List<slang::CompilerOptionEntry> target;
    List<slang::CompilerOptionEntry> link;
};

void appendBlobText(slang::IBlob* blob, String& ioText)
{
    if (blob)
        ioText.append(
            (const char*)blob->getBufferPointer(),
            (const char*)blob->getBufferPointer() + blob->getBufferSize());
}

// How the program is built: the fixture's module + entry point composite, linked with
// `linkWithOptions` and the link-level options, or a library module with no entry points compiled
// as a whole. That module is then the program itself, and a module's own option set is a copy of
// the session's.
enum class ProgramKind
{
    LinkedEntryPoint,
    LibraryModule,
};

const char* kLibraryModuleSource = "RWStructuredBuffer<float> output;\n"
                                   "public void store(uint i) { output[i] = float(i); }\n";

// Compile the fixture for `format` with the options in `levels`, and return the code and every
// diagnostic produced along the way as text.
SlangResult compileFixture(
    slang::IGlobalSession* globalSession,
    SlangCompileTarget format,
    const OptionLevels& levels,
    String& outCode,
    String& outDiagnostics,
    ProgramKind programKind = ProgramKind::LinkedEntryPoint)
{
    slang::TargetDesc targetDesc = {};
    targetDesc.format = format;
    targetDesc.compilerOptionEntries = levels.target.getBuffer();
    targetDesc.compilerOptionEntryCount = uint32_t(levels.target.getCount());

    slang::SessionDesc sessionDesc = {};
    sessionDesc.targets = &targetDesc;
    sessionDesc.targetCount = 1;
    sessionDesc.compilerOptionEntries = levels.session.getBuffer();
    sessionDesc.compilerOptionEntryCount = uint32_t(levels.session.getCount());

    ComPtr<slang::ISession> session;
    SLANG_RETURN_ON_FAIL(globalSession->createSession(sessionDesc, session.writeRef()));

    ComPtr<slang::IBlob> diagnostics;
    ComPtr<slang::IModule> module(
        programKind == ProgramKind::LibraryModule
            ? session->loadModuleFromSourceString(
                  "library",
                  "library.slang",
                  kLibraryModuleSource,
                  diagnostics.writeRef())
            : session->loadModule(
                  "tests/downstream/downstream-args-composition.slang",
                  diagnostics.writeRef()));
    appendBlobText(diagnostics, outDiagnostics);
    if (!module)
        return SLANG_FAIL;

    ComPtr<slang::IBlob> code;
    SlangResult result = SLANG_OK;
    if (programKind == ProgramKind::LibraryModule)
    {
        diagnostics = nullptr;
        result = module->getTargetCode(0, code.writeRef(), diagnostics.writeRef());
        appendBlobText(diagnostics, outDiagnostics);
    }
    else
    {
        ComPtr<slang::IEntryPoint> entryPoint;
        SLANG_RETURN_ON_FAIL(module->findEntryPointByName("computeMain", entryPoint.writeRef()));

        slang::IComponentType* components[] = {module.get(), entryPoint.get()};
        ComPtr<slang::IComponentType> composite;
        diagnostics = nullptr;
        result = session->createCompositeComponentType(
            components,
            SLANG_COUNT_OF(components),
            composite.writeRef(),
            diagnostics.writeRef());
        appendBlobText(diagnostics, outDiagnostics);
        SLANG_RETURN_ON_FAIL(result);

        ComPtr<slang::IComponentType> linked;
        diagnostics = nullptr;
        result = composite->linkWithOptions(
            linked.writeRef(),
            uint32_t(levels.link.getCount()),
            levels.link.getBuffer(),
            diagnostics.writeRef());
        appendBlobText(diagnostics, outDiagnostics);
        SLANG_RETURN_ON_FAIL(result);

        diagnostics = nullptr;
        result = linked->getEntryPointCode(0, 0, code.writeRef(), diagnostics.writeRef());
        appendBlobText(diagnostics, outDiagnostics);
    }
    appendBlobText(code, outCode);
    return result;
}

} // namespace

// The session asks spirv-opt to strip debug names, and linking adds an unrelated spirv-opt pass.
// The session's `--strip-debug` must still run, so no OpName survives.
SLANG_UNIT_TEST(downstreamArgsSessionArgsSurviveLinkTimeArgs)
{
    slang::IGlobalSession* globalSession = unitTestContext->slangGlobalSession;

    // Without `--strip-debug` the output has debug names, so their absence below is meaningful.
    {
        OptionLevels levels;
        levels.link.add(makeDownstreamArgs("spirv-opt", "--eliminate-dead-functions"));
        String code, diagnostics;
        SLANG_CHECK_ABORT(SLANG_SUCCEEDED(
            compileFixture(globalSession, SLANG_SPIRV_ASM, levels, code, diagnostics)));
        SLANG_CHECK(code.indexOf("OpName") != -1);
    }

    OptionLevels levels;
    levels.session.add(makeDownstreamArgs("spirv-opt", "--strip-debug"));
    levels.link.add(makeDownstreamArgs("spirv-opt", "--eliminate-dead-functions"));
    String code, diagnostics;
    SLANG_CHECK_ABORT(
        SLANG_SUCCEEDED(compileFixture(globalSession, SLANG_SPIRV_ASM, levels, code, diagnostics)));
    SLANG_CHECK(code.indexOf("OpEntryPoint") != -1);
    SLANG_CHECK(code.indexOf("OpName") == -1);
}

// The same composition between the session and a target: the `TargetDesc` names spirv-opt for an
// unrelated pass, and the session's `--strip-debug` must still run.
SLANG_UNIT_TEST(downstreamArgsSessionArgsSurviveTargetArgs)
{
    slang::IGlobalSession* globalSession = unitTestContext->slangGlobalSession;

    OptionLevels levels;
    levels.session.add(makeDownstreamArgs("spirv-opt", "--strip-debug"));
    levels.target.add(makeDownstreamArgs("spirv-opt", "--eliminate-dead-functions"));
    String code, diagnostics;
    SLANG_CHECK_ABORT(
        SLANG_SUCCEEDED(compileFixture(globalSession, SLANG_SPIRV_ASM, levels, code, diagnostics)));
    SLANG_CHECK(code.indexOf("OpEntryPoint") != -1);
    SLANG_CHECK(code.indexOf("OpName") == -1);
}

// Arguments reach the tool from the least specific level to the most specific one, so a tool where
// a later argument overrides an earlier one gives the more specific level precedence. Slang's
// spirv-opt wrapper stops at the first flag that spirv-opt does not know (see slang-glslang.cpp),
// so with an unknown flag at each level the error names the session's flag, which comes first.
SLANG_UNIT_TEST(downstreamArgsLessSpecificLevelComesFirst)
{
    slang::IGlobalSession* globalSession = unitTestContext->slangGlobalSession;

    OptionLevels levels;
    levels.session.add(makeDownstreamArgs("spirv-opt", "--session-pass-that-does-not-exist"));
    levels.target.add(makeDownstreamArgs("spirv-opt", "--target-pass-that-does-not-exist"));
    levels.link.add(makeDownstreamArgs("spirv-opt", "--link-pass-that-does-not-exist"));
    String code, diagnostics;
    SLANG_CHECK(
        SLANG_FAILED(compileFixture(globalSession, SLANG_SPIRV_ASM, levels, code, diagnostics)));
    SLANG_CHECK(diagnostics.indexOf("session-pass-that-does-not-exist") != -1);
    SLANG_CHECK(diagnostics.indexOf("target-pass-that-does-not-exist") == -1);
    SLANG_CHECK(diagnostics.indexOf("link-pass-that-does-not-exist") == -1);

    // Without the session's flag, the target's flag is the first one.
    levels.session.clear();
    code = String();
    diagnostics = String();
    SLANG_CHECK(
        SLANG_FAILED(compileFixture(globalSession, SLANG_SPIRV_ASM, levels, code, diagnostics)));
    SLANG_CHECK(diagnostics.indexOf("target-pass-that-does-not-exist") != -1);
    SLANG_CHECK(diagnostics.indexOf("link-pass-that-does-not-exist") == -1);
}

// The reported NVRTC case: the session selects `compute_86` for a target whose capability implies
// `sm_80`, and linking adds the unrelated `--fmad=false`. The PTX must still target `sm_86`.
// Repeating the session's architecture at link time must not forward it twice, because NVRTC
// rejects an architecture that is given more than once.
SLANG_UNIT_TEST(downstreamArgsNvrtcArchitectureSurvivesLinkTimeArgs)
{
    slang::IGlobalSession* globalSession = unitTestContext->slangGlobalSession;
    if (SLANG_FAILED(globalSession->checkPassThroughSupport(SLANG_PASS_THROUGH_NVRTC)))
    {
        SLANG_IGNORE_TEST;
    }

    slang::CompilerOptionEntry capability = {};
    capability.name = slang::CompilerOptionName::Capability;
    capability.value.kind = slang::CompilerOptionValueKind::Int;
    capability.value.intValue0 = globalSession->findCapability("_cuda_sm_8_0");

    OptionLevels levels;
    levels.session.add(makeDownstreamArgs("nvrtc", "--gpu-architecture=compute_86"));
    levels.target.add(capability);
    levels.link.add(makeDownstreamArgs("nvrtc", "--fmad=false"));
    {
        String code, diagnostics;
        SLANG_CHECK_ABORT(
            SLANG_SUCCEEDED(compileFixture(globalSession, SLANG_PTX, levels, code, diagnostics)));
        SLANG_CHECK(code.indexOf(".target sm_86") != -1);
    }

    levels.link.add(makeDownstreamArgs("nvrtc", "--gpu-architecture=compute_86"));
    {
        String code, diagnostics;
        SLANG_CHECK_ABORT(
            SLANG_SUCCEEDED(compileFixture(globalSession, SLANG_PTX, levels, code, diagnostics)));
        SLANG_CHECK(code.indexOf(".target sm_86") != -1);
    }
}

// A library module compiled as a whole is the program itself, and its own option set is a copy of
// the session's, so the session's entries reach the merge both from the module and from the
// target. The target's own architecture must still reach NVRTC, the session's `--fmad=false` must
// reach it only once (NVRTC rejects a repeated `--fmad`), and the session's entries must come
// first. NVRTC reports the first option it does not recognize.
SLANG_UNIT_TEST(downstreamArgsNvrtcLibraryModuleComposesSessionAndTargetArgs)
{
    slang::IGlobalSession* globalSession = unitTestContext->slangGlobalSession;
    if (SLANG_FAILED(globalSession->checkPassThroughSupport(SLANG_PASS_THROUGH_NVRTC)))
    {
        SLANG_IGNORE_TEST;
    }

    slang::CompilerOptionEntry capability = {};
    capability.name = slang::CompilerOptionName::Capability;
    capability.value.kind = slang::CompilerOptionValueKind::Int;
    capability.value.intValue0 = globalSession->findCapability("_cuda_sm_8_0");

    {
        OptionLevels levels;
        levels.session.add(makeDownstreamArgs("nvrtc", "--fmad=false"));
        levels.target.add(capability);
        levels.target.add(makeDownstreamArgs("nvrtc", "--gpu-architecture=compute_86"));
        String code, diagnostics;
        SLANG_CHECK_ABORT(SLANG_SUCCEEDED(compileFixture(
            globalSession,
            SLANG_PTX,
            levels,
            code,
            diagnostics,
            ProgramKind::LibraryModule)));
        SLANG_CHECK(code.indexOf(".target sm_86") != -1);
    }

    {
        OptionLevels levels;
        levels.session.add(makeDownstreamArgs("nvrtc", "--session-option-that-does-not-exist"));
        levels.target.add(makeDownstreamArgs("nvrtc", "--target-option-that-does-not-exist"));
        String code, diagnostics;
        SLANG_CHECK(SLANG_FAILED(compileFixture(
            globalSession,
            SLANG_PTX,
            levels,
            code,
            diagnostics,
            ProgramKind::LibraryModule)));
        SLANG_CHECK(diagnostics.indexOf("session-option-that-does-not-exist") != -1);
        SLANG_CHECK(diagnostics.indexOf("target-option-that-does-not-exist") == -1);
    }
}
