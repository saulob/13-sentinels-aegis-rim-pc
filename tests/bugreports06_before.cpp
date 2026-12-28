// The recompiler with the two shared corrections of report 13S-MQVR5U taken out (see CMakeLists.txt), under other names, so
// that the corpus can translate every shader both ways in one program.
#pragma clang diagnostic ignored "-Wall"
#pragma clang diagnostic ignored "-Wextra"

#define TranslateProgram TranslateProgramBefore
#define GenerateBlocks GenerateBlocksBefore
#define EmitControlFlowGraph EmitControlFlowGraphBefore
#define BuildASL BuildASLBefore
#define PhiSimplificationPass PhiSimplificationPassBefore
#define PhiScc PhiSccBefore
#define PhiSccFinder PhiSccFinderBefore
#define CommonOp CommonOpBefore

#include "before_structured_control_flow.cpp"
#include "before_phi_simplification_pass.cpp"
#include "before_recompiler.cpp"
