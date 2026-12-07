// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MotionCollisionBank.h"

#include "MGStrikeKinematics.h"
#include "MontageGraph/MontageGraphTypes.h"

void UCollisionTracerBank::PostLoad()
{
	Super::PostLoad();

	// Derived, so a bank baked before it carries it too.
	DeriveWindowChainRoots();

	// A stale bank deserialises cleanly and looks well formed; it just means something different.  Say so
	// at load rather than letting it sweep somewhere plausible-but-wrong.  IsCurrent() keeps it off the
	// solver either way.
	if (IsStale() && (!Samples.IsEmpty() || !Segments.IsEmpty()))
	{
		if (IsCurrent())
		{
			UE_LOG(LogMontageGraph, Log,
				TEXT("UCollisionTracerBank '%s': baked at version %d without the aim chain; its aim turns rigidly "
				     "until the owning montage graph is re-baked (version %d)."),
				*GetPathName(), BankVersion, CurrentBankVersion);
		}
		else
		{
			UE_LOG(LogMontageGraph, Error,
				TEXT("UCollisionTracerBank '%s': baked at version %d, code expects %d. It will not sweep until the "
				     "owning montage graph is re-baked."),
				*GetPathName(), BankVersion, CurrentBankVersion);
		}
	}
}

void UCollisionTracerBank::DeriveWindowChainRoots()
{
	for (const FCollisionSweepSegment& Segment : Segments)
	{
		if (Segment.SampleCount <= 0 || Segment.SampleOffset < 0 || Segment.SampleOffset + Segment.SampleCount > Samples.Num())
		{
			continue;
		}
		FVector Sum = FVector::ZeroVector;
		for (int32 Each = 0; Each < Segment.SampleCount; ++Each)
		{
			Sum += Samples[Segment.SampleOffset + Each].ChainRoot;
		}
		const FVector3f Mean(Sum / Segment.SampleCount);
		for (int32 Each = 0; Each < Segment.SampleCount; ++Each)
		{
			Samples[Segment.SampleOffset + Each].WindowChainRoot = Mean;
		}
	}
}

void UCollisionTracerBank::GetActiveSegmentIndices(const float Time, TArray<int32>& OutActiveIndices) const
{
	OutActiveIndices.Reset();

	for (int32 i = 0; i < Segments.Num(); ++i)
	{
		const FCollisionSweepSegment& Seg = Segments[i];

		// Sorted by StartTime: nothing further along can be active.
		if (Seg.StartTime > Time)
		{
			break;
		}

		if (Seg.ContainsTime(Time))
		{
			OutActiveIndices.Add(i);
		}
	}
}

int32 UCollisionTracerBank::FindSampleAtOrBefore(const TConstArrayView<FMGStrikeSample> SegmentSamples, const float Time)
{
	const int32 Num = SegmentSamples.Num();
	if (Num <= 1)
	{
		return 0;
	}

	// Upper bound: the first sample strictly after Time.  The one before it is the answer.
	int32 Low  = 0;
	int32 High = Num;
	while (Low < High)
	{
		const int32 Mid = Low + (High - Low) / 2;
		if (SegmentSamples[Mid].Time <= Time)
		{
			Low = Mid + 1;
		}
		else
		{
			High = Mid;
		}
	}
	return FMath::Clamp(Low - 1, 0, Num - 1);
}

FMGStrikeSample UCollisionTracerBank::SampleAt(const FCollisionSweepSegment& Segment, const float Time) const
{
	const TConstArrayView<FMGStrikeSample> Run = GetSegmentSamples(Segment);
	if (Run.IsEmpty())
	{
		return FMGStrikeSample();
	}

	const int32 A = FindSampleAtOrBefore(Run, Time);
	const int32 B = FMath::Min(A + 1, Run.Num() - 1);
	return MGStrike::Interpolate(Run[A], Run[B], Time);
}

#if WITH_EDITOR
void UCollisionTracerBank::ResetBank()
{
	Segments.Reset();
	Samples.Reset();
	MontageLength = 0.f;
}

int32 UCollisionTracerBank::BeginSegment()
{
	FCollisionSweepSegment& Desc = Segments.AddDefaulted_GetRef();
	Desc.SampleOffset = Samples.Num();
	Desc.SampleCount  = 0;
	return Segments.Num() - 1;
}

void UCollisionTracerBank::AppendSample(const FMGStrikeSample& Sample)
{
	checkf(Segments.Num() > 0, TEXT("UCollisionTracerBank::AppendSample — call BeginSegment() first."));

	FCollisionSweepSegment& Open = Segments.Last();
	ensureMsgf(Open.SampleCount == 0 || Samples.Last().Time < Sample.Time,
		TEXT("UCollisionTracerBank::AppendSample — sample times must increase (%f after %f)."),
		Sample.Time, Open.SampleCount > 0 ? Samples.Last().Time : -1.f);

	Samples.Add(Sample);
	++Open.SampleCount;
}

void UCollisionTracerBank::FinalizeSegment(const int32 DescIndex, const FCollisionSweepSegment& MetaData)
{
	checkf(Segments.IsValidIndex(DescIndex),
		TEXT("UCollisionTracerBank::FinalizeSegment — DescIndex %d is out of range (Num=%d)."), DescIndex, Segments.Num());

	const int32 SavedOffset = Segments[DescIndex].SampleOffset;
	const int32 SavedCount  = Segments[DescIndex].SampleCount;

	Segments[DescIndex]              = MetaData;
	Segments[DescIndex].SampleOffset = SavedOffset;
	Segments[DescIndex].SampleCount  = SavedCount;
}

void UCollisionTracerBank::SortAndValidate()
{
	// Only descriptors move; each keeps pointing at its own slice of Samples.
	Segments.Sort([](const FCollisionSweepSegment& A, const FCollisionSweepSegment& B)
	{
		return A.StartTime < B.StartTime;
	});

	for (int32 i = 0; i < Segments.Num(); ++i)
	{
		const FCollisionSweepSegment& Seg = Segments[i];
		ensureAlwaysMsgf(Seg.SampleCount >= 0 && Seg.SampleOffset >= 0 && Seg.SampleOffset + Seg.SampleCount <= Samples.Num(),
			TEXT("UCollisionTracerBank: Segment[%d] out of range (Offset=%d Count=%d Samples=%d)."),
			i, Seg.SampleOffset, Seg.SampleCount, Samples.Num());
		ensureAlwaysMsgf(Seg.StartTime <= Seg.EndTime,
			TEXT("UCollisionTracerBank: Segment[%d] has an inverted range [%.3f, %.3f]."), i, Seg.StartTime, Seg.EndTime);
	}
	DeriveWindowChainRoots();
}
#endif
