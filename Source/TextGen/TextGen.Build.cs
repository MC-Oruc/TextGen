using UnrealBuildTool;
using EpicGames.Core;
using System;
using System.Diagnostics;
using System.IO;

public class TextGen : ModuleRules
{
    public TextGen(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "HTTP",
                "Json",
                "JsonUtilities",
                "libzip",
                "DeveloperSettings",
                "ProcessRuntime",
                "Projects",
                "Sockets"
            });

        if (Target.Platform == UnrealTargetPlatform.Win64)
        {

            if (!Target.bBuildEditor && Target.ProjectFile != null)
            {
                StageInstalledLlamacppRuntimes(Target);
                StagePackagedModel(Target);
            }
        }
    }

    private void StageInstalledLlamacppRuntimes(ReadOnlyTargetRules Target)
    {
        ConfigHierarchy GameConfig = ConfigCache.ReadHierarchy(
            ConfigHierarchyType.Game,
            DirectoryReference.FromFile(Target.ProjectFile),
            Target.Platform);
        const string SettingsSection = "/Script/TextGen.TextGenProjectSettings";
        string RuntimeTag = GameConfig.GetStructEntryForSetting(
            SettingsSection, "PackagedDefaults", "RuntimeTag") ?? string.Empty;
        if (string.IsNullOrWhiteSpace(RuntimeTag))
        {
            return;
        }

        string RuntimeRoot = Path.Combine(Target.ProjectFile.Directory.FullName, "Saved", "TextGen", "Runtimes",
            "Llamacpp", "Win64");
        string PackagedArchiveRoot = Path.Combine(Target.ProjectFile.Directory.FullName, "Saved", "TextGen",
            "PackagedRuntimes", "Llamacpp", "Win64");
        foreach (string BackendDirectory in new[] { "cuda-13", "cuda-12", "vulkan" })
        {
            string RuntimeDirectory = Path.Combine(RuntimeRoot, BackendDirectory, RuntimeTag);
            ValidateRuntimeInventory(RuntimeDirectory, BackendDirectory, RuntimeTag);
            string ArchivePath = EnsureCompressedRuntimeArchive(
                RuntimeDirectory,
                Path.Combine(PackagedArchiveRoot, BackendDirectory, RuntimeTag, "runtime.zip"));
            string StagedFile = Path.Combine("$(TargetOutputDir)", "TextGen", "Runtimes", "Llamacpp", "Win64",
                BackendDirectory, RuntimeTag, "runtime.zip");
            RuntimeDependencies.Add(StagedFile, ArchivePath, StagedFileType.NonUFS);
        }
    }

    private void StagePackagedModel(ReadOnlyTargetRules Target)
    {
        ConfigHierarchy GameConfig = ConfigCache.ReadHierarchy(
            ConfigHierarchyType.Game,
            DirectoryReference.FromFile(Target.ProjectFile),
            Target.Platform);
        const string SettingsSection = "/Script/TextGen.TextGenProjectSettings";
        string ModelPath = GameConfig.GetStructEntryForSetting(
            SettingsSection, "PackagedDefaults", "ModelPath") ?? string.Empty;
        if (string.IsNullOrWhiteSpace(ModelPath))
        {
            return;
        }

        string CleanModelPath = ModelPath.Trim('\"', '\'').Trim();
        string ProjectRoot = Target.ProjectFile.Directory.FullName;
        string SourceModelPath = Path.IsPathRooted(CleanModelPath)
            ? CleanModelPath
            : Path.Combine(ProjectRoot, CleanModelPath);

        if (!File.Exists(SourceModelPath))
        {
            throw new BuildException(
                $"TextGen PackagedDefaults GGUF model was not found: {SourceModelPath}");
        }

        string RelativePath = CleanModelPath.Replace('/', Path.DirectorySeparatorChar)
            .TrimStart(Path.DirectorySeparatorChar);
        string StagedFile = Path.Combine("$(TargetOutputDir)", RelativePath);
        RuntimeDependencies.Add(StagedFile, SourceModelPath, StagedFileType.NonUFS);
    }

    private static void ValidateRuntimeInventory(string RuntimeDirectory, string BackendDirectory, string RuntimeTag)
    {
        if (!File.Exists(Path.Combine(RuntimeDirectory, "llama-server.exe")))
        {
            throw new BuildException(
                $"TextGen {BackendDirectory} llama.cpp runtime {RuntimeTag} is not installed. Open the editor and wait for automatic runtime preparation before packaging.");
        }
        if (BackendDirectory == "vulkan")
        {
            if (!File.Exists(Path.Combine(RuntimeDirectory, "ggml-vulkan.dll")))
            {
                throw new BuildException($"TextGen Vulkan runtime {RuntimeTag} is incomplete: {RuntimeDirectory}");
            }
            return;
        }
        if (Directory.GetFiles(RuntimeDirectory, "cudart*.dll").Length == 0
            || Directory.GetFiles(RuntimeDirectory, "cublas*.dll").Length == 0)
        {
            throw new BuildException($"TextGen {BackendDirectory} runtime {RuntimeTag} has incomplete CUDA dependencies: {RuntimeDirectory}");
        }
    }

    private static string EnsureCompressedRuntimeArchive(string SourceDirectory, string ArchivePath)
    {
        DateTime LatestSourceUtc = DateTime.MinValue;
        foreach (string FilePath in Directory.GetFiles(SourceDirectory, "*", SearchOption.AllDirectories))
        {
            DateTime WriteUtc = File.GetLastWriteTimeUtc(FilePath);
            if (WriteUtc > LatestSourceUtc)
            {
                LatestSourceUtc = WriteUtc;
            }
        }

        if (File.Exists(ArchivePath) && File.GetLastWriteTimeUtc(ArchivePath) >= LatestSourceUtc)
        {
            return ArchivePath;
        }

        Directory.CreateDirectory(Path.GetDirectoryName(ArchivePath)!);
        string TempArchive = ArchivePath + ".tmp";
        if (File.Exists(TempArchive))
        {
            File.Delete(TempArchive);
        }

        string EscapedSource = SourceDirectory.Replace("'", "''");
        string EscapedDest = TempArchive.Replace("'", "''");
        string Script =
            $"Add-Type -AssemblyName System.IO.Compression.FileSystem; " +
            $"[System.IO.Compression.ZipFile]::CreateFromDirectory('{EscapedSource}', '{EscapedDest}', [System.IO.Compression.CompressionLevel]::SmallestSize, $false)";

        using Process ZipProcess = new Process();
        ZipProcess.StartInfo = new ProcessStartInfo
        {
            FileName = "powershell.exe",
            Arguments = $"-NoProfile -NonInteractive -Command \"{Script}\"",
            UseShellExecute = false,
            RedirectStandardError = true,
            CreateNoWindow = true
        };
        ZipProcess.Start();
        string StdErr = ZipProcess.StandardError.ReadToEnd();
        ZipProcess.WaitForExit();
        if (ZipProcess.ExitCode != 0 || !File.Exists(TempArchive))
        {
            throw new BuildException(
                $"TextGen failed to compress packaged runtime '{SourceDirectory}' (exit {ZipProcess.ExitCode}): {StdErr}");
        }

        File.Move(TempArchive, ArchivePath, true);
        return ArchivePath;
    }
}
