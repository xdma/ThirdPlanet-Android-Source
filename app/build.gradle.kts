import java.util.Properties

plugins { id("com.android.application"); id("org.jetbrains.kotlin.android") }

// The key lives outside git, in signing/ (made by tools/make-key.sh) or in the folder that TP_SIGNING names. Without it a release
// is built unsigned.
val keyFolder: File = System.getenv("TP_SIGNING")?.let { File(it) } ?: rootProject.file("signing")
val signing = Properties().apply { File(keyFolder, "signing.properties").takeIf { it.exists() }?.inputStream()?.use { load(it) } }

android {
    namespace = "app.thirdplanet"
    compileSdk = 36
    buildToolsVersion = "36.1.0"
    ndkVersion = "29.0.14206865"
    defaultConfig {
        applicationId = "app.thirdplanet"
        minSdk = 26
        targetSdk = 36
        versionCode = 4
        versionName = "1.0.3"
        // Where the source of exactly this version is (GPL, section 6): About and NOTICE point there.
        buildConfigField("String", "SOURCE", "\"https://github.com/xdma/ThirdPlanet-Android-Source/releases/tag/v$versionName\"")
        externalNativeBuild { cmake { arguments += "-DANDROID_STL=c++_shared" } }
        // The phone's APK is arm64 alone; -Ptp.abis=x86_64 (or a list) builds for an emulator.
        ndk { abiFilters += (findProperty("tp.abis") as String? ?: "arm64-v8a").split(",") }
    }
    if (signing.isNotEmpty()) signingConfigs.create("local") {
        storeFile = File(keyFolder, signing.getProperty("file"))
        storePassword = signing.getProperty("password")
        keyAlias = signing.getProperty("alias")
        keyPassword = signing.getProperty("password")
        enableV1Signing = false
        enableV2Signing = true
        enableV3Signing = true
    }
    buildTypes {
        release {
            isMinifyEnabled = false
            ndk { debugSymbolLevel = "SYMBOL_TABLE" }       // (in the bundle only, for Play's crash reports)
            signingConfig = signingConfigs.findByName("local")
        }
    }
    externalNativeBuild { cmake { path = file("../native/CMakeLists.txt"); version = "3.31.6" } }
    buildFeatures { prefab = true; buildConfig = true }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    kotlinOptions { jvmTarget = "17"; allWarningsAsErrors = false }
    packaging { jniLibs { useLegacyPackaging = false } }
    lint { abortOnError = true; checkReleaseBuilds = false }
    dependenciesInfo { includeInApk = false; includeInBundle = false }
}

// bundletool, the version the Android plugin itself uses, for tools/bundle.sh:  gradlew :app:bundletool "-Pbt=validate|--bundle=FILE"
val bundletool: Configuration by configurations.creating
dependencies { implementation("com.google.oboe:oboe:1.11.2"); bundletool("com.android.tools.build:bundletool:1.18.1") }
tasks.register<JavaExec>("bundletool") {
    classpath = bundletool; mainClass = "com.android.tools.build.bundletool.BundleToolMain"; workingDir = rootDir
    args = (findProperty("bt") as String? ?: "help").split("|")
}
