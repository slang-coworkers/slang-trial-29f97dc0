// unit-test-downstream-args.cpp
//
// Tests for CompilerOptionSet::getDownstreamArgs, the accessor that gathers the arguments forwarded
// to a downstream compiler (nvrtc, dxc, ...).

#include "slang/slang-compiler-options.h"
#include "unit-test/slang-unit-test.h"

using namespace Slang;

// Multiple `DownstreamArgs` entries for the same tool are concatenated in insertion order.
SLANG_UNIT_TEST(downstreamArgsForSameToolAreConcatenated)
{
    CompilerOptionSet options;

    CompilerOptionValue first;
    first.kind = CompilerOptionValueKind::String;
    first.stringValue = "nvrtc";
    first.stringValue2 = "--first";
    options.add(CompilerOptionName::DownstreamArgs, first);

    CompilerOptionValue second;
    second.kind = CompilerOptionValueKind::String;
    second.stringValue = "nvrtc";
    second.stringValue2 = "--second";
    options.add(CompilerOptionName::DownstreamArgs, second);

    List<String> args = options.getDownstreamArgs(String("nvrtc"));

    SLANG_CHECK_ABORT(args.getCount() == 2);
    SLANG_CHECK(args[0] == "--first");
    SLANG_CHECK(args[1] == "--second");
}

static void addDownstreamArgs(CompilerOptionSet& options, const char* tool, const char* args)
{
    CompilerOptionValue value;
    value.kind = CompilerOptionValueKind::String;
    value.stringValue = tool;
    value.stringValue2 = args;
    options.add(CompilerOptionName::DownstreamArgs, value);
}

// Merge the option sets the way `TargetProgram` does: the program's own options override, and the
// target's options (which already inherit the session's) fill in.
static List<String> getMergedDownstreamArgs(
    const CompilerOptionSet& programOptions,
    const CompilerOptionSet& targetOptions,
    const char* tool)
{
    CompilerOptionSet merged;
    merged.overrideWith(programOptions);
    merged.inheritFrom(targetOptions);
    return merged.getDownstreamArgs(String(tool));
}

// A link-time argument for a tool is added after the session's arguments for that tool; it does
// not replace them.
SLANG_UNIT_TEST(downstreamArgsComposeAcrossLevels)
{
    CompilerOptionSet session;
    addDownstreamArgs(session, "nvrtc", "--gpu-architecture=compute_86");
    addDownstreamArgs(session, "dxc", "-Gis");

    CompilerOptionSet target;
    target.inheritFrom(session);

    CompilerOptionSet linked;
    addDownstreamArgs(linked, "nvrtc", "--fmad=false");

    List<String> args = getMergedDownstreamArgs(linked, target, "nvrtc");
    SLANG_CHECK_ABORT(args.getCount() == 2);
    SLANG_CHECK(args[0] == "--gpu-architecture=compute_86");
    SLANG_CHECK(args[1] == "--fmad=false");

    List<String> dxcArgs = getMergedDownstreamArgs(linked, target, "dxc");
    SLANG_CHECK_ABORT(dxcArgs.getCount() == 1);
    SLANG_CHECK(dxcArgs[0] == "-Gis");
}

// A target's own arguments for a tool are added after the session's, as `Linkage::addTarget`
// composes them.
SLANG_UNIT_TEST(downstreamArgsTargetArgsFollowSessionArgs)
{
    CompilerOptionSet session;
    addDownstreamArgs(session, "nvrtc", "--gpu-architecture=compute_86");

    CompilerOptionSet targetDesc;
    addDownstreamArgs(targetDesc, "nvrtc", "--fmad=false");

    CompilerOptionSet target;
    target.inheritFrom(session);
    target.overrideWith(targetDesc);

    List<String> args = target.getDownstreamArgs(String("nvrtc"));
    SLANG_CHECK_ABORT(args.getCount() == 2);
    SLANG_CHECK(args[0] == "--gpu-architecture=compute_86");
    SLANG_CHECK(args[1] == "--fmad=false");
}

// An entry that reaches the merge from two levels is forwarded once, at the less specific level.
SLANG_UNIT_TEST(downstreamArgsRepeatedEntryIsForwardedOnce)
{
    CompilerOptionSet session;
    addDownstreamArgs(session, "nvrtc", "--gpu-architecture=compute_86");

    CompilerOptionSet targetDesc;
    addDownstreamArgs(targetDesc, "nvrtc", "--fmad=false");

    CompilerOptionSet target;
    target.inheritFrom(session);
    target.overrideWith(targetDesc);

    // A module's own option set is a copy of the session's, so when a module is the program the
    // session entry arrives both from the program and from the target. NVRTC rejects an
    // architecture that is given twice, and the session's entry still comes before the target's.
    {
        List<String> args = getMergedDownstreamArgs(session, target, "nvrtc");
        SLANG_CHECK_ABORT(args.getCount() == 2);
        SLANG_CHECK(args[0] == "--gpu-architecture=compute_86");
        SLANG_CHECK(args[1] == "--fmad=false");
    }

    // Inheriting the same set again changes nothing, and inheriting a set that has grown since
    // keeps its order.
    {
        CompilerOptionSet grown;
        addDownstreamArgs(grown, "nvrtc", "--gpu-architecture=compute_86");
        addDownstreamArgs(grown, "nvrtc", "-DSECOND");

        CompilerOptionSet inherited;
        inherited.inheritFrom(session);
        inherited.inheritFrom(session);
        inherited.inheritFrom(grown);
        List<String> args = inherited.getDownstreamArgs(String("nvrtc"));
        SLANG_CHECK_ABORT(args.getCount() == 2);
        SLANG_CHECK(args[0] == "--gpu-architecture=compute_86");
        SLANG_CHECK(args[1] == "-DSECOND");
    }

    // A link-time entry that repeats a session entry leaves the session's entries in their order,
    // which matters for a tool such as spirv-opt that runs its passes in argument order.
    {
        CompilerOptionSet passSession;
        addDownstreamArgs(passSession, "spirv-opt", "--first-pass");
        addDownstreamArgs(passSession, "spirv-opt", "--second-pass");
        CompilerOptionSet passTarget;
        passTarget.inheritFrom(passSession);
        CompilerOptionSet passLinked;
        addDownstreamArgs(passLinked, "spirv-opt", "--first-pass");
        addDownstreamArgs(passLinked, "spirv-opt", "--link-pass");

        List<String> args = getMergedDownstreamArgs(passLinked, passTarget, "spirv-opt");
        SLANG_CHECK_ABORT(args.getCount() == 3);
        SLANG_CHECK(args[0] == "--first-pass");
        SLANG_CHECK(args[1] == "--second-pass");
        SLANG_CHECK(args[2] == "--link-pass");
    }
}
