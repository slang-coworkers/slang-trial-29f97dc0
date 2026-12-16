// Loaded by the downstream-argument composition unit tests in
// tools/slang-unit-test/unit-test-downstream-args-composition.cpp.
//TEST_IGNORE_FILE:

// The tests give `DownstreamArgs` for one tool at two levels (the session, and the target or link
// time) and check that the tool receives both. For SPIR-V they observe the session's
// `spirv-opt --strip-debug` through the OpName instructions it removes, so the shader needs debug
// names to remove: the buffer, `helper` and the entry point all get one.

RWStructuredBuffer<float> outputBuffer;

float helper(uint i)
{
    return float(i) * 2.0f + 1.0f;
}

[shader("compute")]
[numthreads(1, 1, 1)]
void computeMain(uint3 tid: SV_DispatchThreadID)
{
    outputBuffer[tid.x] = helper(tid.x);
}
