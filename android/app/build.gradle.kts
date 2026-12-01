plugins {
    id("com.android.application")
}

// Release signing comes from the environment (GitHub secrets in CI). Without it
// the APK is signed with the debug key: it installs, but cannot update an APK
// signed with another key.
val releaseKeystore = System.getenv("TAMAPOKE_KEYSTORE")?.let { file(it) }?.takeIf { it.exists() }
val sdlJava = file("../third_party/SDL/android-project/app/src/main/java")
val gameAssets = layout.buildDirectory.dir("generated/tamapoke-assets")

android {
    namespace = "io.github.eperdeme.tamapoke"
    compileSdk = 35

    defaultConfig {
        applicationId = "io.github.eperdeme.tamapoke.game"
        minSdk = 24
        targetSdk = 35
        versionCode = (System.getenv("TAMAPOKE_VERSION_CODE") ?: "1").toInt()
        versionName = System.getenv("TAMAPOKE_VERSION_NAME") ?: "1.0"
        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64")
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    sourceSets {
        getByName("main") {
            java.srcDir(sdlJava)          // SDLActivity and friends, from fetch_sdl.sh
            assets.srcDir(gameAssets)     // sprites and cries, from unpack_assets.py
        }
    }

    signingConfigs {
        if (releaseKeystore != null) {
            create("release") {
                storeFile = releaseKeystore
                storePassword = System.getenv("TAMAPOKE_KEYSTORE_PASSWORD")
                keyAlias = System.getenv("TAMAPOKE_KEY_ALIAS")
                keyPassword = System.getenv("TAMAPOKE_KEY_PASSWORD")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = if (releaseKeystore != null) signingConfigs.getByName("release")
                            else signingConfigs.getByName("debug")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

// The sprites and cries the board keeps on its microSD card, unpacked from the
// committed web/*.pak bundles into the APK's assets.
val unpackAssets by tasks.registering(Exec::class) {
    inputs.files(fileTree("../../web") { include("*.pak") })
    inputs.file("../unpack_assets.py")
    outputs.dir(gameAssets)
    commandLine("python3", file("../unpack_assets.py").path, gameAssets.get().asFile.path)
}

tasks.named("preBuild") {
    dependsOn(unpackAssets)
    doFirst {
        if (!sdlJava.exists()) throw GradleException("SDL2 sources missing: run android/fetch_sdl.sh first")
    }
}
