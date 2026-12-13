// Writes Bellows/Source/Bellows/Renderer/LTCTables.inl: the tables rectangle and disk area lights are
// shaded with (linearly transformed cosines, Heitz, Dupuy, Hill and Neubelt 2016).
//
// For each roughness and view angle, it finds the 3x3 matrix M that turns a clamped cosine into the
// closest match to Bellows' specular lobe (GGX with the height-correlated Smith term, as PBR.glsl's
// EvaluateLight), and works out how much light that lobe reflects in all, with and without Fresnel.
// It also tabulates how much of a sphere cap above a surface lies above its horizon, which the shader
// uses to cut a light's polygon at the horizon without clipping it.
//
// Build and run (about two minutes in a Release build, far longer in a Debug one):
//   cmake --build build/linux-debug --target GenerateLTCTables
//   build/linux-debug/bin/GenerateLTCTables Bellows/Source/Bellows/Renderer/LTCTables.inl

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

	constexpr int c_Size = 64;
	constexpr double c_Pi = 3.14159265358979323846;
	constexpr double c_MinAlpha = 0.001;	// GGX alpha (roughness squared) of the table's smoothest column
	constexpr double c_MinCosView = 0.0025;	// The view is never quite on the horizon

	struct Vec3
	{
		double X = 0.0, Y = 0.0, Z = 0.0;
	};
	Vec3 operator+(Vec3 a, Vec3 b) { return { a.X + b.X, a.Y + b.Y, a.Z + b.Z }; }
	Vec3 operator-(Vec3 a, Vec3 b) { return { a.X - b.X, a.Y - b.Y, a.Z - b.Z }; }
	Vec3 operator*(Vec3 a, double s) { return { a.X * s, a.Y * s, a.Z * s }; }
	double Dot(Vec3 a, Vec3 b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }
	double Length(Vec3 a) { return std::sqrt(Dot(a, a)); }
	Vec3 Normalize(Vec3 a) { return a * (1.0 / Length(a)); }

	struct Matrix
	{
		double M[3][3] = {};
		Vec3 Apply(Vec3 v) const
		{
			return { M[0][0] * v.X + M[0][1] * v.Y + M[0][2] * v.Z, M[1][0] * v.X + M[1][1] * v.Y + M[1][2] * v.Z,
				M[2][0] * v.X + M[2][1] * v.Y + M[2][2] * v.Z };
		}
		double Determinant() const
		{
			return M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0])
				+ M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
		}
		Matrix Inverse() const
		{
			Matrix r;
			const double det = Determinant();
			for (int i = 0; i < 3; i++)
				for (int j = 0; j < 3; j++)
				{
					const int i1 = (j + 1) % 3, i2 = (j + 2) % 3, j1 = (i + 1) % 3, j2 = (i + 2) % 3;
					r.M[i][j] = (M[i1][j1] * M[i2][j2] - M[i1][j2] * M[i2][j1]) / det;
				}
			return r;
		}
	};

	// a, b, c of the fitted matrix: M = F [a 0 b; 0 c 0; 0 0 1], F the frame about the lobe's mean
	// direction, which an isotropic lobe with the view in the xz plane needs.
	using Parameters = std::array<double, 3>;

	Matrix Multiply(const Matrix& x, const Matrix& y)
	{
		Matrix r;
		for (int i = 0; i < 3; i++)
			for (int j = 0; j < 3; j++)
				for (int k = 0; k < 3; k++)
					r.M[i][j] += x.M[i][k] * y.M[k][j];
		return r;
	}

	// Bellows' specular lobe times the cosine, with Fresnel 1: D * Vis * NdotL (PBR.glsl).
	double GGX(double NdotH, double alpha)
	{
		const double a2 = alpha * alpha;
		const double d = NdotH * NdotH * (a2 - 1.0) + 1.0;
		return a2 / (c_Pi * d * d);
	}
	double Visibility(double NdotV, double NdotL, double alpha)
	{
		const double a2 = alpha * alpha;
		const double ggxV = NdotL * std::sqrt(NdotV * NdotV * (1.0 - a2) + a2);
		const double ggxL = NdotV * std::sqrt(NdotL * NdotL * (1.0 - a2) + a2);
		return 0.5 / (ggxV + ggxL);
	}
	double Lobe(Vec3 V, Vec3 L, double alpha)
	{
		if (L.Z <= 0.0)
			return 0.0;
		const Vec3 H = Normalize(V + L);
		return GGX(H.Z, alpha) * Visibility(V.Z, L.Z, alpha) * L.Z;
	}
	// The density of directions drawn by SampleLobe.
	double LobePdf(Vec3 V, Vec3 L, double alpha)
	{
		const Vec3 H = Normalize(V + L);
		const double VdotH = Dot(V, H);
		if (VdotH <= 0.0 || H.Z <= 0.0)
			return 0.0;
		return GGX(H.Z, alpha) * H.Z / (4.0 * VdotH);
	}
	Vec3 SampleLobe(Vec3 V, double alpha, double u1, double u2)
	{
		const double phi = 2.0 * c_Pi * u2;
		const double tan2 = alpha * alpha * u1 / (1.0 - u1);
		const double cosTheta = 1.0 / std::sqrt(1.0 + tan2);
		const double sinTheta = std::sqrt(std::max(0.0, 1.0 - cosTheta * cosTheta));
		const Vec3 H { sinTheta * std::cos(phi), sinTheta * std::sin(phi), cosTheta };
		return H * (2.0 * Dot(V, H)) - V;
	}

	// The clamped cosine M transforms: D(w) = D_o(M^-1 w / |M^-1 w|) * |det M^-1| / |M^-1 w|^3.
	struct Transformed
	{
		Matrix M, Inverse;
		double InverseDeterminant = 1.0;
		explicit Transformed(const Matrix& m) : M(m), Inverse(m.Inverse()), InverseDeterminant(std::abs(Inverse.Determinant())) {}
		double Density(Vec3 w) const
		{
			const Vec3 o = Inverse.Apply(w);
			const double length = Length(o);
			const double cosine = std::max(o.Z / length, 0.0) / c_Pi;
			return cosine * InverseDeterminant / (length * length * length);
		}
		Vec3 Sample(double u1, double u2) const
		{
			const double r = std::sqrt(u1), phi = 2.0 * c_Pi * u2;
			return Normalize(M.Apply({ r * std::cos(phi), r * std::sin(phi), std::sqrt(std::max(0.0, 1.0 - u1)) }));
		}
	};

	double RadicalInverse(unsigned bits)
	{
		bits = (bits << 16u) | (bits >> 16u);
		bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
		bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
		bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
		bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
		return static_cast<double>(bits) * 2.3283064365386963e-10;
	}
	// Hammersley points, kept off 0 and 1.
	void Point(int i, int count, double& u1, double& u2)
	{
		u1 = (static_cast<double>(i) + 0.5) / count;
		u2 = RadicalInverse(static_cast<unsigned>(i));
	}

	struct Fit
	{
		Vec3 V;
		double Alpha = 1.0;
		double Total = 1.0;			// The lobe's integral with Fresnel 1
		double FresnelPart = 0.0;	// Its integral weighted by (1 - VdotH)^5
		Vec3 Average;				// Its mean direction (not normalized)
		Matrix Frame;				// Columns: x and y about the mean direction, and the mean direction
		std::vector<Vec3> LobeSamples;
		std::vector<double> LobeValues, LobePdfs;
		static constexpr int c_Samples = 1024;

		Fit(Vec3 v, double alpha) : V(v), Alpha(alpha)
		{
			// The lobe's totals, by importance sampling.
			constexpr int c_TotalSamples = 16384;
			double total = 0.0, fresnel = 0.0;
			Vec3 average;
			for (int i = 0; i < c_TotalSamples; i++)
			{
				double u1, u2;
				Point(i, c_TotalSamples, u1, u2);
				const Vec3 L = SampleLobe(V, Alpha, u1, u2);
				const double pdf = LobePdf(V, L, Alpha);
				if (L.Z <= 0.0 || pdf <= 0.0)
					continue;
				const double weight = Lobe(V, L, Alpha) / pdf;
				const Vec3 H = Normalize(V + L);
				total += weight;
				average = average + L * weight;
				fresnel += weight * std::pow(1.0 - std::clamp(Dot(V, H), 0.0, 1.0), 5.0);
			}
			Total = total / c_TotalSamples;
			FresnelPart = fresnel / c_TotalSamples;
			Average = average * (1.0 / c_TotalSamples);
			const Vec3 mean = Normalize(Average);
			Frame.M[0][0] = mean.Z;
			Frame.M[2][0] = -mean.X;
			Frame.M[1][1] = 1.0;
			Frame.M[0][2] = mean.X;
			Frame.M[2][2] = mean.Z;

			for (int i = 0; i < c_Samples; i++)
			{
				double u1, u2;
				Point(i, c_Samples, u1, u2);
				const Vec3 L = SampleLobe(V, Alpha, u1, u2);
				LobeSamples.push_back(L);
				LobeValues.push_back(Lobe(V, L, Alpha) / Total);
				LobePdfs.push_back(LobePdf(V, L, Alpha));
			}
		}

		// How far the transformed cosine is from the normalized lobe: the integral of their squared
		// difference, from samples of both (balance heuristic).
		Matrix FromParameters(const Parameters& p) const
		{
			Matrix shape;
			shape.M[0][0] = p[0];
			shape.M[0][2] = p[1];
			shape.M[1][1] = p[2];
			shape.M[2][2] = 1.0;
			return Multiply(Frame, shape);
		}

		double Error(const Parameters& p) const
		{
			if (p[0] <= 1e-7 || p[2] <= 1e-7)
				return 1e30;
			const Matrix m = FromParameters(p);
			const Transformed d(m);
			double error = 0.0;
			for (int i = 0; i < c_Samples; i++)
			{
				const Vec3 L = LobeSamples[i];
				const double value = L.Z > 0.0 ? d.Density(L) : 0.0;
				const double difference = value - LobeValues[i];
				const double pdf = LobePdfs[i] + value;
				if (pdf > 0.0)
					error += difference * difference / pdf;

				double u1, u2;
				Point(i, c_Samples, u1, u2);
				const Vec3 S = d.Sample(u1, u2);
				const double sampleValue = d.Density(S);
				const double lobeValue = Lobe(V, S, Alpha) / Total;
				const double sampleDifference = sampleValue - lobeValue;
				const double samplePdf = LobePdf(V, S, Alpha) + sampleValue;
				if (samplePdf > 0.0)
					error += sampleDifference * sampleDifference / samplePdf;
			}
			return error / c_Samples;
		}
	};

	// Nelder-Mead, from 'start' with steps 'scale'.
	Parameters Minimize(const Fit& fit, Parameters start, const Parameters& scale)
	{
		constexpr int n = 3;
		std::array<Parameters, n + 1> points;
		std::array<double, n + 1> values;
		for (int i = 0; i <= n; i++)
		{
			points[i] = start;
			if (i > 0)
				points[i][i - 1] += scale[i - 1];
			values[i] = fit.Error(points[i]);
		}
		for (int iteration = 0; iteration < 600; iteration++)
		{
			std::array<int, n + 1> order;
			for (int i = 0; i <= n; i++)
				order[i] = i;
			std::sort(order.begin(), order.end(), [&values](int a, int b) { return values[a] < values[b]; });
			const int best = order[0], worst = order[n], secondWorst = order[n - 1];
			if (std::abs(values[worst] - values[best]) <= 1e-9 * (std::abs(values[best]) + 1e-12))
				break;
			Parameters centroid {};
			for (int i = 0; i <= n; i++)
				if (i != worst)
					for (int k = 0; k < n; k++)
						centroid[k] += points[i][k] / n;
			auto along = [&](double t)
			{
				Parameters p;
				for (int k = 0; k < n; k++)
					p[k] = centroid[k] + t * (points[worst][k] - centroid[k]);
				return p;
			};
			const Parameters reflected = along(-1.0);
			const double reflectedValue = fit.Error(reflected);
			if (reflectedValue < values[best])
			{
				const Parameters expanded = along(-2.0);
				const double expandedValue = fit.Error(expanded);
				if (expandedValue < reflectedValue)
				{
					points[worst] = expanded;
					values[worst] = expandedValue;
				}
				else
				{
					points[worst] = reflected;
					values[worst] = reflectedValue;
				}
			}
			else if (reflectedValue < values[secondWorst])
			{
				points[worst] = reflected;
				values[worst] = reflectedValue;
			}
			else
			{
				const bool outside = reflectedValue < values[worst];
				const Parameters contracted = along(outside ? -0.5 : 0.5);
				const double contractedValue = fit.Error(contracted);
				if (contractedValue < (outside ? reflectedValue : values[worst]))
				{
					points[worst] = contracted;
					values[worst] = contractedValue;
				}
				else
				{
					for (int i = 0; i <= n; i++)
						if (i != best)
						{
							for (int k = 0; k < n; k++)
								points[i][k] = points[best][k] + 0.5 * (points[i][k] - points[best][k]);
							values[i] = fit.Error(points[i]);
						}
				}
			}
		}
		int best = 0;
		for (int i = 1; i <= n; i++)
			if (values[i] < values[best])
				best = i;
		return points[best];
	}

	// The part of a sphere cap's form factor above the horizon, over its whole form factor (0 to 1, as
	// cosine-weighted solid angle): the cap's axis at cos(elevation from the normal) 'z', its form factor
	// unclipped 'length' (the sine of its half angle, squared).
	double SphereClip(double z, double length)
	{
		const double sinHalf = std::sqrt(std::clamp(length, 0.0, 1.0));
		const double cosHalf = std::sqrt(std::max(0.0, 1.0 - sinHalf * sinHalf));
		const Vec3 axis { std::sqrt(std::max(0.0, 1.0 - z * z)), 0.0, z };
		const Vec3 tangent { z, 0.0, -axis.X }, bitangent { 0.0, 1.0, 0.0 };
		if (length < 1e-6)
			return std::max(z, 0.0);
		constexpr int c_Rings = 256, c_Spokes = 256;
		double clipped = 0.0;
		for (int i = 0; i < c_Rings; i++)
		{
			// Uniform in solid angle over the cap.
			const double cosTheta = 1.0 - (1.0 - cosHalf) * (i + 0.5) / c_Rings;
			const double sinTheta = std::sqrt(std::max(0.0, 1.0 - cosTheta * cosTheta));
			for (int j = 0; j < c_Spokes; j++)
			{
				const double phi = 2.0 * c_Pi * (j + 0.5) / c_Spokes;
				const Vec3 w = axis * cosTheta + tangent * (sinTheta * std::cos(phi)) + bitangent * (sinTheta * std::sin(phi));
				clipped += std::max(w.Z, 0.0);
			}
		}
		const double solidAngle = 2.0 * c_Pi * (1.0 - cosHalf);
		const double formFactor = clipped / (c_Rings * c_Spokes) * solidAngle / c_Pi;
		return formFactor / length;
	}

}

int main(int argc, char** argv)
{
	if (argc != 2)
	{
		std::fprintf(stderr, "Usage: GenerateLTCTables <output .inl>\n");
		return 1;
	}

	// [roughness][view] -> M^-1 (normalized so its middle entry is 1): m00, m02, m20, m22.
	std::vector<std::array<double, 4>> inverse(c_Size * c_Size);
	// [roughness][view] -> the lobe's total without Fresnel's share, and Fresnel's share.
	std::vector<std::array<double, 2>> totals(c_Size * c_Size);
	double worstError = 0.0;

	for (int r = c_Size - 1; r >= 0; r--)
	{
		const double roughness = static_cast<double>(r) / (c_Size - 1);
		const double alpha = std::max(roughness * roughness, c_MinAlpha);
		Parameters previous {};
		for (int v = 0; v < c_Size; v++)
		{
			const double t = static_cast<double>(v) / (c_Size - 1);
			const double cosView = std::max(1.0 - t * t, c_MinCosView);
			const Vec3 V { std::sqrt(1.0 - cosView * cosView), 0.0, cosView };
			const Fit fit(V, alpha);

			// Start from the better of the last view angle's fit and a cosine scaled by alpha (about the
			// lobe's mean direction, which the frame follows).
			const Parameters scaled { alpha, 0.0, alpha };
			const Parameters start = v == 0 || fit.Error(scaled) < fit.Error(previous) ? scaled : previous;
			const Parameters scale { 0.05 * start[0], 0.05 * std::max(start[0], 0.01), 0.05 * start[2] };
			Parameters best = Minimize(fit, start, scale);
			// Polish from where it stopped.
			best = Minimize(fit, best, { 0.01 * best[0], 0.01 * std::max(best[0], 0.01), 0.01 * best[2] });
			previous = best;
			worstError = std::max(worstError, fit.Error(best));

			const Matrix m = fit.FromParameters(best);
			const Matrix inv = m.Inverse();
			const double middle = inv.M[1][1];
			inverse[r * c_Size + v] = { inv.M[0][0] / middle, inv.M[0][2] / middle, inv.M[2][0] / middle, inv.M[2][2] / middle };
			totals[r * c_Size + v] = { fit.Total - fit.FresnelPart, fit.FresnelPart };
		}
		std::fprintf(stderr, "roughness %.3f done\n", roughness);
	}

	std::vector<double> sphere(c_Size * c_Size);
	for (int l = 0; l < c_Size; l++)
		for (int z = 0; z < c_Size; z++)
			sphere[l * c_Size + z] = SphereClip(2.0 * z / (c_Size - 1) - 1.0, static_cast<double>(l) / (c_Size - 1));

	FILE* out = std::fopen(argv[1], "w");
	if (!out)
	{
		std::fprintf(stderr, "Can't write %s\n", argv[1]);
		return 1;
	}
	std::fprintf(out, "// Written by Tools/LTC/GenerateLTCTables.cpp; don't edit by hand.\n");
	std::fprintf(out, "// Rows are roughness 0 to 1, columns sqrt(1 - cos(view angle)) 0 to 1, %d each.\n\n", c_Size);
	std::fprintf(out, "// RGBA: the inverse matrix's m00, m02, m20, m22 (its m11 is 1).\n");
	std::fprintf(out, "static constexpr float c_LTCMatrix[%d] = {\n", c_Size * c_Size * 4);
	for (int i = 0; i < c_Size * c_Size; i++)
		std::fprintf(out, "\t%.8ef, %.8ef, %.8ef, %.8ef,\n", inverse[i][0], inverse[i][1], inverse[i][2], inverse[i][3]);
	std::fprintf(out, "};\n\n");
	std::fprintf(out, "// RGBA: the lobe's total less Fresnel's share, Fresnel's share, and (rows its form factor 0 to 1,\n");
	std::fprintf(out, "// columns its axis' cosine -1 to 1) how much of a sphere cap is above the horizon, then 0.\n");
	std::fprintf(out, "static constexpr float c_LTCAmplitude[%d] = {\n", c_Size * c_Size * 4);
	for (int i = 0; i < c_Size * c_Size; i++)
		std::fprintf(out, "\t%.8ef, %.8ef, %.8ef, 0.0f,\n", totals[i][0], totals[i][1], sphere[i]);
	std::fprintf(out, "};\n");
	std::fclose(out);
	std::fprintf(stderr, "Wrote %s (worst fit error %.4g)\n", argv[1], worstError);
	return 0;
}
