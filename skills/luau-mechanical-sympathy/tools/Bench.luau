--!strict
--!optimize 2

--[[
	Bench, v0.2.0
	A/B timing inside Studio. Give it two or more functions, each taking a count and doing its
	work that many times, and it tells you which one is faster and how sure it is.
		local Bench = require(path.to.Bench)
		Bench.print(Bench.compare({
			Floor = function(Count) for i = 1, Count do Sink = math.floor(X) end end,
			Idiv = function(Count) for i = 1, Count do Sink = X // 1 end end,
		}))
	Run it in a local place, not in a Team Create session.
]]

--//===---------------------------------===//
--// Constants
--//===---------------------------------===//

const DEFAULTS: Options = {
	Rounds = 31,
	TargetSeconds = 0.002,
	MaxCount = 2 ^ 24,
	Resamples = 2000,
	Yield = true,
	FrameHz = 60,
	Seed = 1,
}

const SIGNIFICANT_DIFFERENCE: number	= 0.03
const SIGNIFICANT_CONFIDENCE: number	= 0.95
const PROBABLE_CONFIDENCE: number		= 0.75

const NEXT_INTEGER	= Random.new().NextInteger

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const Bench = {}

--//===---------------------------------===//
--// Private
--//===---------------------------------===//

const function SORTED_MEDIAN(Sorted: array<number>, Size: size_t): number
	const Half: size_t = Size // 2
	return if Size % 2 == 1 then Sorted[Half + 1] else (Sorted[Half] + Sorted[Half + 1]) * 0.5
end

const function SORTED_QUANTILE(Sorted: array<number>, Size: size_t, Q: number): number
	const Index: number	= math.clamp(Q * (Size - 1) + 1, 1, Size)
	const Low: size_t	= math.floor(Index)
	const High: size_t	= math.min(Low + 1, Size)
	return Sorted[Low] + (Sorted[High] - Sorted[Low]) * (Index - Low)
end

const function SORTED(Values: array<number>): array<number>
	const Copy: array<number> = table.clone(Values)
	table.sort(Copy)
	return Copy
end

const function ROUND(Value: number, Scale: number): string
	return tostring(math.round(Value * Scale) / Scale)
end

const function PAD(Text: string, Width: size_t): string
	const Missing: size_t = Width - #Text
	return if Missing > 0 then Text .. string.rep(' ', Missing) else Text
end

const function TIME(Candidate: Candidate, Count: size_t): (number, number)
	const Before: number	= gcinfo()
	const Start: number		= os.clock()
	Candidate(Count)
	const Elapsed: number	= os.clock() - Start
	return Elapsed, math.max(gcinfo() - Before, 0)
end

const function CALIBRATE(Candidate: Candidate, Settings: Options): size_t
	const Target: number	= Settings.TargetSeconds
	const Limit: size_t		= Settings.MaxCount
	local Count: size_t		= 1

	while Count < Limit do
		const Fastest: number = math.min((TIME(Candidate, Count)), (TIME(Candidate, Count)), (TIME(Candidate, Count)))
		if Fastest >= Target then break end
		Count *= 2
	end
	return Count
end

const function SHUFFLE(Order: array<size_t>, Rng: Random): ()
	for i: size_t = #Order, 2, -1 do
		const j: size_t		= NEXT_INTEGER(Rng, 1, i)
		Order[i], Order[j]	= Order[j], Order[i]
	end
end

const function JUDGE(Ratios: array<number>, Settings: Options, Rng: Random): Pair
	const Size: size_t				= #Ratios
	const Resamples: size_t			= Settings.Resamples
	const Medians: array<number>	= table.create(Resamples) :: array<number>
	const Sample: array<number>		= table.create(Size) :: array<number>
	local Above: size_t				= 0

	for r: size_t = 1, Resamples do
		for i: size_t = 1, Size do Sample[i] = Ratios[NEXT_INTEGER(Rng, 1, Size)] end
		table.sort(Sample)
		const M: number	= SORTED_MEDIAN(Sample, Size)
		Medians[r]		= M
		if M > 1 then Above += 1 end
	end
	table.sort(Medians)

	const Ratio: number				= SORTED_MEDIAN(SORTED(Ratios), Size)
	const FirstFaster: boolean		= Ratio > 1
	const Share: number				= Above / Resamples
	const Confidence: number		= if FirstFaster then Share else 1 - Share
	const Difference: number		= math.abs(Ratio - 1)

	const Verdict: string = if Confidence >= SIGNIFICANT_CONFIDENCE and Difference >= SIGNIFICANT_DIFFERENCE then 'SIGNIFICANTLY_FASTER'
		elseif Confidence >= PROBABLE_CONFIDENCE then 'PROBABLY_FASTER'
		else 'TIE'

	return {
		Ratio		= Ratio,
		Low			= SORTED_QUANTILE(Medians, Resamples, 0.025),
		High		= SORTED_QUANTILE(Medians, Resamples, 0.975),
		Confidence	= Confidence,
		Verdict		= Verdict,
		FirstFaster	= FirstFaster,
	} :: Pair
end

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Times every candidate in shuffled, interleaved rounds and judges every pair.
function Bench.compare(Candidates: hash<string, Candidate>, Overrides: hash<string, auto>?): Result
	const Settings: Options		= table.clone(DEFAULTS)
	for Key: string, Value: auto in Overrides or {} do (Settings :: auto)[Key] = Value end
	const Rng: Random			= Random.new(Settings.Seed)
	const Rounds: size_t		= Settings.Rounds

	const Names: array<string>	= {}
	local Size: size_t			= 0
	for Name: string in Candidates do
		Size += 1
		Names[Size] = Name
	end
	table.sort(Names)

	const List: array<Candidate>			= table.create(Size) :: array<Candidate>
	const Counts: array<size_t>				= table.create(Size) :: array<size_t>
	const Seconds: array<array<number>>		= table.create(Size) :: array<array<number>>
	const Kilobytes: array<array<number>>	= table.create(Size) :: array<array<number>>
	const Order: array<size_t>				= table.create(Size) :: array<size_t>

	for i: size_t = 1, Size do
		const Candidate: Candidate = Candidates[Names[i]]
		Candidate(1)
		List[i], Order[i]					= Candidate, i
		Counts[i]							= CALIBRATE(Candidate, Settings)
		Seconds[i], Kilobytes[i]			= table.create(Rounds) :: array<number>, table.create(Rounds) :: array<number>
	end

	for Round: size_t = 1, Rounds do
		SHUFFLE(Order, Rng)
		for _, i: size_t in Order do
			const Count: size_t						= Counts[i]
			const Elapsed: number, Grown: number	= TIME(List[i], Count)
			Seconds[i][Round]	= Elapsed / Count
			Kilobytes[i][Round]	= Grown / Count
		end
		if Settings.Yield then task.wait() end
	end

	const Frame: number		= 1e9 / Settings.FrameHz
	const Rows: array<Row>	= table.create(Size) :: array<Row>
	for i: size_t = 1, Size do
		const Times: array<number>	= SORTED(Seconds[i])
		const PerCall: number		= SORTED_MEDIAN(Times, Rounds) * 1e9
		Rows[i] = {
			Name			= Names[i],
			Nanoseconds		= PerCall,
			Low				= SORTED_QUANTILE(Times, Rounds, 0.1) * 1e9,
			High			= SORTED_QUANTILE(Times, Rounds, 0.9) * 1e9,
			BytesPerCall	= SORTED_QUANTILE(SORTED(Kilobytes[i]), Rounds, 0.9) * 1024,
			FramePercent	= PerCall / Frame * 100,
			Count			= Counts[i],
		} :: Row
	end

	const Pairs: array<PairResult>	= {}
	const Ratios: array<number>		= table.create(Rounds) :: array<number>
	local PairCount: size_t			= 0
	for i: size_t = 1, Size - 1 do
		const First: array<number> = Seconds[i]
		for j: size_t = i + 1, Size do
			const Second: array<number> = Seconds[j]
			for Round: size_t = 1, Rounds do Ratios[Round] = Second[Round] / First[Round] end

			const P: Pair	= JUDGE(Ratios, Settings, Rng)
			PairCount		+= 1
			Pairs[PairCount] = {
				A			= Names[i],
				B			= Names[j],
				Faster		= if P.Verdict == 'TIE' then nil elseif P.FirstFaster then Names[i] else Names[j],
				Ratio		= P.Ratio,
				Low			= P.Low,
				High		= P.High,
				Confidence	= P.Confidence,
				Verdict		= P.Verdict,
			} :: PairResult
		end
	end

	table.sort(Rows, function(A: Row, B: Row): boolean return A.Nanoseconds < B.Nanoseconds end)
	return { Rows = Rows, Pairs = Pairs, Rounds = Rounds } :: Result
end

-- Turns a result into text: one line per candidate, then one per pair.
function Bench.format(Data: Result): string
	const Lines: array<string>	= {}
	const Best: number			= if Data.Rows[1] then Data.Rows[1].Nanoseconds else 1
	local Count: size_t			= 0

	for _, R: Row in Data.Rows do
		Count += 1
		Lines[Count] = PAD(R.Name, 28) .. PAD(ROUND(R.Nanoseconds, 10) .. ' ns', 14)
			.. 'x' .. PAD(ROUND(R.Nanoseconds / Best, 100), 6)
			.. '[' .. ROUND(R.Low, 10) .. ', ' .. ROUND(R.High, 10) .. ']  '
			.. ROUND(R.BytesPerCall, 1) .. ' B/call  '
			.. ROUND(R.FramePercent, 1e4) .. '% frame'
	end
	for _, P: PairResult in Data.Pairs do
		Count += 1
		Lines[Count] = P.A .. ' vs ' .. P.B .. ': ' .. P.Verdict .. ' ' .. (P.Faster or '-')
			.. '  B/A ' .. ROUND(P.Ratio, 1000)
			.. '  95% CI [' .. ROUND(P.Low, 1000) .. ', ' .. ROUND(P.High, 1000) .. ']'
			.. '  confidence ' .. ROUND(P.Confidence * 100, 1) .. '%'
	end
	if #Data.Rows > 1 then
		for _, R: Row in Data.Rows do
			if R.BytesPerCall > 0 then
				Count += 1
				Lines[Count] = 'note: ' .. R.Name .. ' allocates, and the GC work it leaves behind slows the others too. Time it alone to be sure.'
			end
		end
	end
	return table.concat(Lines, '\n')
end

-- Prints Bench.format(Data).
function Bench.print(Data: Result): ()
	print('\n' .. Bench.format(Data))
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type auto		= any
type size_t		= number

type array<T=size_t>			= { T }
type hash<K=string, V=size_t>	= { [K]: V }

export type Candidate	= (Count: size_t) -> ()

export type Options = {
	Rounds			: size_t,
	TargetSeconds	: number,
	MaxCount		: size_t,
	Resamples		: size_t,
	Yield			: boolean,
	FrameHz			: number,
	Seed			: number,
}

type Pair = {
	Ratio		: number,
	Low			: number,
	High		: number,
	Confidence	: number,
	Verdict		: string,
	FirstFaster	: boolean,
}

export type Row = {
	Name			: string,
	Nanoseconds		: number,
	Low				: number,
	High			: number,
	BytesPerCall	: number,
	FramePercent	: number,
	Count			: size_t,
}

export type PairResult = {
	A			: string,
	B			: string,
	Faster		: string?,
	Ratio		: number,
	Low			: number,
	High		: number,
	Confidence	: number,
	Verdict		: string,
}

export type Result = {
	Rows	: array<Row>,
	Pairs	: array<PairResult>,
	Rounds	: size_t,
}

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return Bench
