/* detect_color.cpp - reserved translation unit.
 * The colour/motion blob detector lives inline in engine.cpp so it can share
 * Detector::Impl state. This file keeps the build recipe stable if a second
 * detector flavour (neural, EGG_HAVE_ORT) is added later.
 */
#include "engine.hpp"

#if defined(EGG_HAVE_ORT)
/* Placeholder for the ONNX path: link onnxruntime.lib and implement
 * Detector::DetectNeural here. Kept out of the default build so the shipped
 * binary has no external DLL dependencies.
 */
#endif
