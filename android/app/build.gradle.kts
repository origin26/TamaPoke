plugins {
    id("com.android.application")
}

// Signing. Android only installs an update over an app signed with the SAME
// key, and uninstalling first deletes the save -- so every build must sign
// with one key. With GitHub secrets set (see README) that is your private
// release key. Without them it is keys/tamapoke-shared.keystore, committed on
// purpose: a fixed key, so updates install in place. It is not a secret, so it
// only proves "built from this repository", which is all a sideloaded game needs.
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
        create("release") {
            if (releaseKeystore != null) {
                storeFile = releaseKeystore
                storePassword = System.getenv("TAMAPOKE_KEYSTORE_PASSWORD")
                keyAlias = System.getenv("TAMAPOKE_KEY_ALIAS")
                keyPassword = System.getenv("TAMAPOKE_KEY_PASSWORD")
            } else {
                storeFile = file("../keys/tamapoke-shared.keystore")
                storePassword = "tamapoke"
                keyAlias = "tamapoke"
                keyPassword = "tamapoke"
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("release")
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
