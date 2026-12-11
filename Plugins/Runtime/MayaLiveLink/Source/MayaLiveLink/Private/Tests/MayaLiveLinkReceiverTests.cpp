// SPDX-License-Identifier: MIT
#include "MayaLiveLinkMessageBusSource.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Features/IModularFeatures.h"
#include "ILiveLinkClient.h"
#include "MessageEndpointBuilder.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMayaLiveLinkSessionTaskTest, "MayaLiveLink.Receiver.QueuedWorkAfterDisconnect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMayaLiveLinkSessionTaskTest::RunTest(const FString&)
{
	auto& Client = IModularFeatures::Get().GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName);
	auto Source = MakeShared<FMayaLiveLinkMessageBusSource>(FText::FromString(TEXT("Test")), FText::GetEmpty(), FMessageAddress::NewAddress(), 0.0);
	const FGuid Id = Client.AddSource(Source);
	int32 Calls = 0;
	auto BeforeDisconnect = Source->MakeSessionTask([&Calls]() { ++Calls; });
	Source->MakeSessionTask([&Calls]() { ++Calls; })();
	TestEqual(TEXT("Current connection runs work"), Calls, 1);
	Source->RequestSourceShutdown();
	BeforeDisconnect();
	TestEqual(TEXT("Disconnected source drops queued work"), Calls, 1);
	Client.RemoveSource(Id);
	return true;
}

#if __has_include("LiveLinkCompression.h") && ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 9
#include "LiveLinkCompression.h"
#include "Roles/LiveLinkAnimationRole.h"
#include "Roles/LiveLinkAnimationTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMayaLiveLinkCompressedPoseTest, "MayaLiveLink.Receiver.CompressedSkeleton",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMayaLiveLinkCompressedPoseTest::RunTest(const FString&)
{
	auto& Client = IModularFeatures::Get().GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName);
	TSharedPtr<FMessageEndpoint> Sender = FMessageEndpoint::Builder(TEXT("MayaLiveLinkAutomationSender"));
	if (!TestTrue(TEXT("Message bus available"), Sender.IsValid()))
	{
		return false;
	}
	auto Source = MakeShared<FMayaLiveLinkMessageBusSource>(FText::FromString(TEXT("Test")), FText::GetEmpty(), Sender->GetAddress(), 0.0);
	const FGuid Id = Client.AddSource(Source);
	const FLiveLinkSubjectName Name(*FString::Printf(TEXT("AutomationPose_%s"), *Id.ToString()));
	const FLiveLinkSubjectKey Key(Id, Name);
	const TMap<FName,FString> Annotations{{TEXT("SubjectName"), Name.ToString()}, {TEXT("Role"), ULiveLinkAnimationRole::StaticClass()->GetName()}};
	auto* Skeleton = FMessageEndpoint::MakeMessage<FLiveLinkSkeletonStaticData>();
	Skeleton->BoneNames = {TEXT("Root"), TEXT("Hoof")};
	Skeleton->BoneParents = {INDEX_NONE, 0};
	Sender->Send(Skeleton, EMessageFlags::Reliable, Annotations, nullptr, {Source->GetAddress()}, FTimespan::Zero(), FDateTime::MaxValue());
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	auto CheckPose = [this, &Client, Source, Sender, Key, Annotations, Deadline, bSent = false]() mutable
	{
		if (!bSent && Client.GetSubjects(true, false).Contains(Key))
		{
			FLiveLinkAnimationFrameData Pose;
			Pose.FrameId = 0; // The provider assigns an increasing ID before serialization.
			Pose.MetaData.SceneTime = FQualifiedFrameTime(FFrameNumber(1), FFrameRate(24, 1));
			Pose.Transforms = {FTransform::Identity, FTransform(FVector(3.5, -7.0, 12.25))};
			auto* Wire = FMessageEndpoint::MakeMessage<FLiveLinkSerializedFrameData>();
			const auto Floats = FLiveLinkFloatAnimationFrameData::FromAnimData(Pose);
			TestTrue(TEXT("Engine generated a compressed pose"), Wire->SetTypedPayload(Floats, ELiveLinkPayloadCompressionType::Always));
			Sender->Send(Wire, EMessageFlags::Reliable, Annotations, nullptr, {Source->GetAddress()}, FTimespan::Zero(), FDateTime::MaxValue());
			bSent = true;
		}
		FLiveLinkSubjectFrameData Output;
		if (bSent && Client.IsSubjectValid(Key) && Client.EvaluateFrame_AnyThread(Key.SubjectName, ULiveLinkAnimationRole::StaticClass(), Output))
		{
			const auto* Frame = Output.FrameData.Cast<FLiveLinkAnimationFrameData>();
			if (TestTrue(TEXT("Both bones arrived"), Frame && Frame->Transforms.Num() == 2))
			{
				TestTrue(TEXT("Hoof position survived serialization and receiver dispatch"), Frame->Transforms[1].GetLocation().Equals(FVector(3.5,-7,12.25), 0.001));
			}
			Client.RemoveSource(Key.Source);
			return true;
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			AddError(bSent ? TEXT("Timed out receiving skeletal frame") : TEXT("Timed out receiving skeleton definition"));
			Client.RemoveSource(Key.Source);
			return true;
		}
		return false;
	};
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFunctionLatentCommand>(MoveTemp(CheckPose)));
	return true;
}
#endif
#endif
