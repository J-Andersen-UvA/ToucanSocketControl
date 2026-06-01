using UnrealBuildTool;

public class ToucanSocketControl : ModuleRules
{
	public ToucanSocketControl(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine"
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"HTTPServer",
				"Json",
				"Networking",
				"Projects",
				"Sockets"
			});
	}
}
