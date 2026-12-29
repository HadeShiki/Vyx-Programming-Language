#pragma once

#include <cstddef>

namespace vyx::generated {

struct IrOpcodeMeta {
    bool pure;
    bool writesDst;
    bool foldable;
    bool readsSrc1;
    bool readsSrc2;
    bool readsDst;
    bool readsArgs;
    bool unconditionalJump;
    bool conditionalBranch;
    bool handler;
    bool terminator;
};

inline constexpr IrOpcodeMeta kIrOpcodeMeta[] = {
    {true, true, false, false, false, false, false, false, false, false, false}, /* const */
    {true, true, false, false, false, false, false, false, false, false, false}, /* load */
    {false, false, false, true, false, false, false, false, false, false, false}, /* store */
    {true, true, true, true, true, false, false, false, false, false, false}, /* add */
    {true, true, true, true, true, false, false, false, false, false, false}, /* sub */
    {true, true, true, true, true, false, false, false, false, false, false}, /* mul */
    {true, true, true, true, true, false, false, false, false, false, false}, /* div */
    {true, true, true, true, true, false, false, false, false, false, false}, /* mod */
    {true, true, true, true, false, false, false, false, false, false, false}, /* neg */
    {true, true, true, true, false, false, false, false, false, false, false}, /* not */
    {true, true, true, true, true, false, false, false, false, false, false}, /* eq */
    {true, true, true, true, true, false, false, false, false, false, false}, /* ne */
    {true, true, true, true, true, false, false, false, false, false, false}, /* lt */
    {true, true, true, true, true, false, false, false, false, false, false}, /* gt */
    {true, true, true, true, true, false, false, false, false, false, false}, /* le */
    {true, true, true, true, true, false, false, false, false, false, false}, /* ge */
    {true, true, true, true, true, false, false, false, false, false, false}, /* and */
    {true, true, true, true, true, false, false, false, false, false, false}, /* or */
    {true, true, false, true, false, false, false, false, false, false, false}, /* newarray */
    {true, true, false, true, true, false, false, false, false, false, false}, /* arrayget */
    {false, false, false, true, true, true, false, false, false, false, false}, /* arrayset */
    {true, true, false, true, true, false, false, false, false, false, false}, /* arraylen */
    {true, true, false, true, true, false, false, false, false, false, false}, /* arrayslice */
    {true, true, false, true, false, false, false, false, false, false, false}, /* getfield */
    {false, false, false, true, true, true, false, false, false, false, false}, /* setfield */
    {false, false, false, false, false, false, false, true, false, false, false}, /* jmp */
    {false, false, false, true, false, false, false, false, true, false, false}, /* jfalse */
    {false, false, false, true, false, false, false, false, true, false, false}, /* jtrue */
    {false, true, false, false, false, false, true, false, false, false, false}, /* call */
    {false, false, false, true, false, false, false, false, false, false, false}, /* print */
    {false, true, false, false, false, false, false, false, false, false, false}, /* readline */
    {false, true, false, false, false, false, false, false, false, false, false}, /* readint */
    {false, true, false, false, false, false, false, false, false, false, false}, /* readdouble */
    {false, true, false, true, false, false, false, false, false, false, false}, /* strlen */
    {false, true, false, true, true, false, false, false, false, false, false}, /* strcharat */
    {false, true, false, false, false, false, true, false, false, false, false}, /* strsubstr */
    {false, true, false, true, true, false, false, false, false, false, false}, /* strcontains */
    {false, true, false, true, true, false, false, false, false, false, false}, /* strindexof */
    {false, true, false, true, true, false, false, false, false, false, false}, /* strsplit */
    {true, true, false, false, false, false, false, false, false, false, false}, /* dictnew */
    {true, true, false, true, true, false, false, false, false, false, false}, /* dictget */
    {false, true, false, true, true, true, false, false, false, false, false}, /* dictset */
    {true, true, false, true, true, false, false, false, false, false, false}, /* dicthas */
    {true, true, false, true, false, false, false, false, false, false, false}, /* dictlen */
    {true, true, false, true, false, false, false, false, false, false, false}, /* dictkeys */
    {false, false, false, false, false, false, false, false, false, true, false}, /* pushhandler */
    {false, false, false, false, false, false, false, false, false, false, false}, /* pophandler */
    {true, true, false, false, false, false, false, false, false, false, false}, /* loaderror */
    {false, false, false, true, false, false, false, false, false, false, false}, /* exit */
    {true, true, false, true, false, false, false, false, false, false, false}, /* readfile */
    {false, true, false, true, true, false, false, false, false, false, false}, /* writefile */
    {true, true, false, true, false, false, false, false, false, false, false}, /* move */
    {false, false, false, true, false, false, false, false, false, false, true}, /* ret */
    {false, true, false, false, false, false, false, false, false, false, false}, /* closure */
    {true, true, false, false, false, false, false, false, false, false, false}, /* getupvalue */
    {false, false, false, false, true, false, false, false, false, false, false}, /* setupvalue */
    {false, false, false, false, false, false, false, false, false, false, false}, /* closeupvalue */
    {false, true, false, true, false, false, true, false, false, false, false}, /* callclosure */
    {false, true, false, false, false, false, true, false, false, false, false}, /* callnative */
    {true, true, false, true, false, false, false, false, false, false, false}, /* newstruct */
    {false, true, false, false, false, false, true, false, false, false, false}, /* spawn */
    {false, false, false, false, false, false, false, false, false, false, false}, /* yield */
    {false, true, false, true, false, false, false, false, false, false, false}, /* channew */
    {false, false, false, true, true, false, false, false, false, false, false}, /* chansend */
    {false, true, false, true, false, false, false, false, false, false, false}, /* chanrecv */
    {false, false, false, true, false, false, false, false, false, false, false}, /* chanclose */
};

inline constexpr std::size_t kIrOpcodeMetaCount =
    sizeof(kIrOpcodeMeta) / sizeof(kIrOpcodeMeta[0]);

}
