#pragma once
#include "Fx.h"

/** Effects large enough to live in files of their own. makeProcessor creates them. */
namespace yosegi
{
std::unique_ptr<Processor> makeDeclick (double sr);
std::unique_ptr<Processor> makeDeclip (double sr);
std::unique_ptr<Processor> makePitch (double sr);
std::unique_ptr<Processor> makeRoom (double sr);
std::unique_ptr<Processor> makeAmp (double sr);
} // namespace yosegi
