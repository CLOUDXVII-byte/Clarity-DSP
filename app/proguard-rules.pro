# Native methods are resolved through JNI RegisterNatives at load time.
-keepclasseswithmembernames class dev.clarity.dsp.audio.NativeAudioEngine { native <methods>; }
