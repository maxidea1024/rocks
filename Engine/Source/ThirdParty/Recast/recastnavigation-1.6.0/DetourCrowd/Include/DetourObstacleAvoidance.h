//
// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//

#ifndef DETOUROBSTACLEAVOIDANCE_H
#define DETOUROBSTACLEAVOIDANCE_H

/// ROCKS: Flags of a boundary segment (Unreal Engine; dtLocalBoundary sets them and the avoidance query reads
/// them, Docs/Design/Navigation 7.6).
enum CrowdBoundaryFlags
{
	DT_CROWD_BOUNDARY_IGNORE = 1 << 0,    ///< A hit later than 0.1 s counts as no hit (a wall near the path end).
};

struct dtObstacleCircle
{
	float p[3];				///< Position of the obstacle
	float vel[3];			///< Velocity of the obstacle
	float dvel[3];			///< Velocity of the obstacle
	float rad;				///< Radius of the obstacle
	float dp[3], np[3];		///< Use for side selection during sampling.
};

struct dtObstacleSegment
{
	float p[3], q[3];		///< End points of the obstacle segment
	bool touch;
	bool canIgnore;		///< ROCKS: the segment has #DT_CROWD_BOUNDARY_IGNORE (Unreal Engine).
};


class dtObstacleAvoidanceDebugData
{
public:
	dtObstacleAvoidanceDebugData();
	~dtObstacleAvoidanceDebugData();
	
	bool init(const int maxSamples);
	void reset();
	void addSample(const float* vel, const float ssize, const float pen,
				   const float vpen, const float vcpen, const float spen, const float tpen);
	
	void normalizeSamples();
	
	inline int getSampleCount() const { return m_nsamples; }
	inline const float* getSampleVelocity(const int i) const { return &m_vel[i*3]; }
	inline float getSampleSize(const int i) const { return m_ssize[i]; }
	inline float getSamplePenalty(const int i) const { return m_pen[i]; }
	inline float getSampleDesiredVelocityPenalty(const int i) const { return m_vpen[i]; }
	inline float getSampleCurrentVelocityPenalty(const int i) const { return m_vcpen[i]; }
	inline float getSamplePreferredSidePenalty(const int i) const { return m_spen[i]; }
	inline float getSampleCollisionTimePenalty(const int i) const { return m_tpen[i]; }

private:
	// Explicitly disabled copy constructor and copy assignment operator.
	dtObstacleAvoidanceDebugData(const dtObstacleAvoidanceDebugData&);
	dtObstacleAvoidanceDebugData& operator=(const dtObstacleAvoidanceDebugData&);

	int m_nsamples;
	int m_maxSamples;
	float* m_vel;
	float* m_ssize;
	float* m_pen;
	float* m_vpen;
	float* m_vcpen;
	float* m_spen;
	float* m_tpen;
};

dtObstacleAvoidanceDebugData* dtAllocObstacleAvoidanceDebugData();
void dtFreeObstacleAvoidanceDebugData(dtObstacleAvoidanceDebugData* ptr);


static const int DT_MAX_PATTERN_DIVS = 32;	///< Max numver of adaptive divs.
static const int DT_MAX_PATTERN_RINGS = 4;	///< Max number of adaptive rings.
static const int DT_MAX_CUSTOM_SAMPLES = 16;	///< ROCKS: max number of samples in a custom pattern (Unreal Engine).
static const unsigned char DT_ADAPTIVE_SAMPLING_PATTERN = 0xff;	///< ROCKS: #dtObstacleAvoidanceParams::patternIdx of adaptive sampling.

struct dtObstacleAvoidanceParams
{
	float velBias;
	float weightDesVel;
	float weightCurVel;
	float weightSide;
	float weightToi;
	float horizTime;
	// ROCKS: Unreal Engine parameters; grid sampling is gone (Docs/Design/Navigation 7.6).
	float sideBiasThreshold;    ///< Side selection dead zone of a circle obstacle (default 0.01).
	float weightRightBias;      ///< Weight preferring passing on the right (default 0).
	unsigned char patternIdx;   ///< Custom pattern index, or #DT_ADAPTIVE_SAMPLING_PATTERN.
	unsigned char adaptiveDivs;	///< adaptive
	unsigned char adaptiveRings;	///< adaptive
	unsigned char adaptiveDepth;	///< adaptive
};

/// ROCKS: A custom sampling pattern (Unreal Engine): sample angles from the desired velocity direction and radii.
struct dtObstacleAvoidancePattern
{
	float angles[DT_MAX_CUSTOM_SAMPLES];    ///< Sample angle from the desired velocity direction (radians).
	float radii[DT_MAX_CUSTOM_SAMPLES];     ///< Sample radius (0...1).
	int nsamples;                           ///< Number of samples.
};

class dtObstacleAvoidanceQuery
{
public:
	dtObstacleAvoidanceQuery();
	~dtObstacleAvoidanceQuery();
	
	/// ROCKS: @p maxCustomPatterns custom pattern slots (Unreal Engine). [Limit: >= 0]
	bool init(const int maxCircles, const int maxSegments, const int maxCustomPatterns);
	
	void reset();

	void addCircle(const float* pos, const float rad,
				   const float* vel, const float* dvel);
				   
	/// ROCKS: @p flags are #CrowdBoundaryFlags (Unreal Engine).
	void addSegment(const float* p, const float* q, const int flags = 0);

	/// ROCKS: Stores a custom pattern (Unreal Engine). False if the slot or the sample count is out of range.
	///  @param[in]		nsamples	The sample count. [Limits: 0 <= value <= #DT_MAX_CUSTOM_SAMPLES]
	bool setCustomSamplingPattern(const int idx, const float* angles, const float* radii, const int nsamples);

	/// ROCKS: Copies a custom pattern out (Unreal Engine). False if the slot is out of range.
	bool getCustomSamplingPattern(const int idx, float* angles, float* radii, int* nsamples) const;

	/// ROCKS: Samples the custom pattern #dtObstacleAvoidanceParams::patternIdx around the desired velocity scaled by
	/// the range multiplier @p vmult (Unreal Engine). An out of range pattern is a contract violation: no avoidance.
	int sampleVelocityCustom(const float* pos, const float rad, const float vmax, const float vmult,
							 const float* vel, const float* dvel, float* nvel,
							 const dtObstacleAvoidanceParams* params,
							 dtObstacleAvoidanceDebugData* debug = 0);

	/// ROCKS: @p vmult is the range multiplier (Unreal Engine).
	int sampleVelocityAdaptive(const float* pos, const float rad, const float vmax, const float vmult,
							   const float* vel, const float* dvel, float* nvel,
							   const dtObstacleAvoidanceParams* params,
							   dtObstacleAvoidanceDebugData* debug = 0);

	/// ROCKS: Adaptive or custom sampling by #dtObstacleAvoidanceParams::patternIdx (Unreal Engine).
	inline int sampleVelocity(const float* pos, const float rad, const float vmax, const float vmult,
							  const float* vel, const float* dvel, float* nvel,
							  const dtObstacleAvoidanceParams* params,
							  dtObstacleAvoidanceDebugData* debug = 0)
	{
		return params->patternIdx == DT_ADAPTIVE_SAMPLING_PATTERN ?
			sampleVelocityAdaptive(pos, rad, vmax, vmult, vel, dvel, nvel, params, debug) :
			sampleVelocityCustom(pos, rad, vmax, vmult, vel, dvel, nvel, params, debug);
	}

	/// ROCKS: The number of custom pattern slots.
	inline int getCustomPatternCount() const { return m_maxPatterns; }
	
	inline int getObstacleCircleCount() const { return m_ncircles; }
	const dtObstacleCircle* getObstacleCircle(const int i) { return &m_circles[i]; }

	inline int getObstacleSegmentCount() const { return m_nsegments; }
	const dtObstacleSegment* getObstacleSegment(const int i) { return &m_segments[i]; }

private:
	// Explicitly disabled copy constructor and copy assignment operator.
	dtObstacleAvoidanceQuery(const dtObstacleAvoidanceQuery&);
	dtObstacleAvoidanceQuery& operator=(const dtObstacleAvoidanceQuery&);

	void prepare(const float* pos, const float* dvel);

	float processSample(const float* vcand, const float cs,
						const float* pos, const float rad,
						const float* vel, const float* dvel,
						dtObstacleAvoidanceDebugData* debug); // ROCKS: no early out (Unreal Engine)

	dtObstacleAvoidanceParams m_params;
	float m_invHorizTime;
	float m_vmax;
	float m_invVmax;

	int m_maxCircles;
	dtObstacleCircle* m_circles;
	int m_ncircles;

	int m_maxSegments;
	dtObstacleSegment* m_segments;
	int m_nsegments;

	int m_maxPatterns; ///< ROCKS: custom pattern slots
	dtObstacleAvoidancePattern* m_customPatterns;
};

dtObstacleAvoidanceQuery* dtAllocObstacleAvoidanceQuery();
void dtFreeObstacleAvoidanceQuery(dtObstacleAvoidanceQuery* ptr);


#endif // DETOUROBSTACLEAVOIDANCE_H
