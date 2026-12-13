# annotator — the end-to-end speech annotation flow (SPRINT-10 TASK-006):
# WAV load → VAD/ASR pre-label → headless editor render → JSON/TextGrid/
# RTTM/CTM export. asr is optional here — without it the sample still builds
# and runs (--asr soft-skips with a note); with it, OA_SAMPLE_HAVE_ASR wires
# the whisper prefill path (same guard pattern as the player sample's audioio).
oa_add_sample(annotator
  GROUP gui
  REQUIRES gui annotation analysis audiocodecs core
  SOURCES annotator.cpp
  LIBS oa_gui oa_annotation oa_analysis oa_audiocodecs oa_core
)
# Guard on TARGET too: oa_add_sample() skips the sample when its group
# (gui) or a required module is disabled, so the target may not exist.
if(BUILD_oa_asr AND TARGET oa_sample_annotator)
  target_link_libraries(oa_sample_annotator PRIVATE oa_asr)
  target_compile_definitions(oa_sample_annotator PRIVATE OA_SAMPLE_HAVE_ASR=1)
endif()