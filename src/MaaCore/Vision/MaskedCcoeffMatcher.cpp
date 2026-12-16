#include "MaskedCcoeffMatcher.h"

#include "MaaUtils/NoWarningCV.hpp"

#include "Utils/Logger.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace asst
{
namespace masked_ccoeff_detail
{
// 稀疏路径使用的每个有效 mask 像素的条目
struct SparseEntry
{
    int16_t dx, dy;   // 相对模板左上角的偏移
    float T_prime[3]; // M*(T_c - μT_c)，per-channel
};

inline float normalize_ccoeff(double num, double sigma_I_sq, double sigma_T_sq, double denom_eps) noexcept
{
    const double denom = std::sqrt(sigma_I_sq * sigma_T_sq);
    if (denom < denom_eps) {
        return 0.0f;
    }
    const double val = num / denom;
    return std::isfinite(val) ? static_cast<float>(std::clamp(val, -1.0, 1.0)) : 0.0f;
}
} // namespace masked_ccoeff_detail

struct MaskedCcoeffMatcher::TemplatePlan
{
    cv::Mat M;                      // CV_32F mask, 0 or 1
    std::array<cv::Mat, 3> T_prime; // M*(T_c - μT_c)，per-channel
    double sigma_T_sq = 0.0;
    double mask_area = 0.0;
    std::vector<masked_ccoeff_detail::SparseEntry> sparse_entries; // 非零 mask 位置列表
    int K = 0;                                                     // sparse_entries.size()
};

MaskedCcoeffMatcher& MaskedCcoeffMatcher::get_instance()
{
    static MaskedCcoeffMatcher instance;
    return instance;
}

void MaskedCcoeffMatcher::sync_cache_revision(const uint64_t revision)
{
    if (m_cache_revision.load(std::memory_order_acquire) == revision) {
        return;
    }
    std::lock_guard lk(m_cache_mtx);
    if (m_cache_revision.load(std::memory_order_relaxed) == revision) {
        return;
    }
    // 清一下缓存
    m_template_plan_cache.clear();
    m_lru_list.clear();
    m_cache_total_bytes = 0;
    m_cache_revision.store(revision, std::memory_order_release);
}

void MaskedCcoeffMatcher::fnv1a_update(uint64_t& h, const void* data, size_t size)
{
    const auto* ptr = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        h ^= ptr[i];
        h *= 1'099'511'628'211ULL;
    }
}

std::string MaskedCcoeffMatcher::make_mat_cache_key(const cv::Mat& mat)
{
    uint64_t h = 14'695'981'039'346'656'037ULL;
    const int meta[] = { mat.rows, mat.cols, mat.type() };
    fnv1a_update(h, meta, sizeof(meta));

    const size_t row_bytes = static_cast<size_t>(mat.cols) * mat.elemSize();
    for (int y = 0; y < mat.rows; ++y) {
        fnv1a_update(h, mat.ptr(y), row_bytes);
    }
    // 捏个hash key
    return "mat:" + std::to_string(mat.rows) + "x" + std::to_string(mat.cols) + ":" + std::to_string(mat.type()) + ":" +
           std::to_string(h);
}

size_t MaskedCcoeffMatcher::calc_plan_bytes(const std::string& key, const TemplatePlan& plan)
{
    size_t b = key.size();
    b += plan.M.total() * plan.M.elemSize();
    for (const auto& t : plan.T_prime) {
        b += t.total() * t.elemSize();
    }
    b += plan.sparse_entries.size() * sizeof(masked_ccoeff_detail::SparseEntry);
    return b;
}

std::shared_ptr<const MaskedCcoeffMatcher::TemplatePlan> MaskedCcoeffMatcher::get_or_build_template_plan(
    const std::string& cache_key,
    const cv::Mat& templ_rgb,
    const cv::Mat& mask_u8,
    int mask_pixels)
{
    // 记录 miss 时的 revision，插入前校验是否已被清缓存
    const uint64_t revision_at_miss = m_cache_revision.load(std::memory_order_acquire);
    {
        std::lock_guard lk(m_cache_mtx);
        if (auto it = m_template_plan_cache.find(cache_key); it != m_template_plan_cache.end()) {
            m_lru_list.splice(m_lru_list.begin(), m_lru_list, it->second.lru_it);
            return it->second.plan;
        }
    }

    cv::Mat templ_f32, mask_f32;
    templ_rgb.convertTo(templ_f32, CV_32F);
    mask_u8.convertTo(mask_f32, CV_32F, 1.0 / 255.0);

    auto plan = std::make_shared<TemplatePlan>();
    plan->M = std::move(mask_f32);
    plan->mask_area = mask_pixels;
    if (plan->mask_area < 1.0) {
        return {};
    }

    std::vector<cv::Mat> T_ch(3);
    cv::split(templ_f32, T_ch);

    for (int c = 0; c < 3; ++c) {
        const double mu_T = cv::sum(plan->M.mul(T_ch[c]))[0] / plan->mask_area;
        plan->T_prime[c] = plan->M.mul(T_ch[c] - mu_T);
        plan->sigma_T_sq += cv::sum(plan->T_prime[c].mul(plan->T_prime[c]))[0];
    }

    for (int v = 0; v < templ_f32.rows; ++v) {
        for (int u = 0; u < templ_f32.cols; ++u) {
            if (plan->M.at<float>(v, u) > 0.5f) {
                masked_ccoeff_detail::SparseEntry e {};
                e.dx = static_cast<int16_t>(u);
                e.dy = static_cast<int16_t>(v);
                for (int c = 0; c < 3; ++c) {
                    e.T_prime[c] = plan->T_prime[c].at<float>(v, u);
                }
                plan->sparse_entries.push_back(e);
            }
        }
    }
    plan->K = static_cast<int>(plan->sparse_entries.size());

    const size_t new_bytes = calc_plan_bytes(cache_key, *plan);

    std::lock_guard lk(m_cache_mtx);

    // 二次检查：另一线程可能已插入同一 key，虽然当前设计使用的是单线程 Runner
    if (auto it = m_template_plan_cache.find(cache_key); it != m_template_plan_cache.end()) {
        m_lru_list.splice(m_lru_list.begin(), m_lru_list, it->second.lru_it);
        return it->second.plan;
    }

    // revision 已变说明缓存在 build 期间被清过，旧数据不缓存
    if (m_cache_revision.load(std::memory_order_relaxed) != revision_at_miss) {
        return plan;
    }

    // 从尾部淘汰直到满足内存上限
    while (m_cache_total_bytes + new_bytes > k_max_cache_bytes && !m_lru_list.empty()) {
        const std::string& victim = m_lru_list.back();
        const size_t victim_bytes = m_template_plan_cache.at(victim).bytes;
        Log.debug(
            "MaskedCcoeffMatcher | evict",
            victim,
            victim_bytes / 1024,
            "KB, total",
            m_cache_total_bytes / 1024,
            "KB");
        m_cache_total_bytes -= victim_bytes;
        m_template_plan_cache.erase(victim);
        m_lru_list.pop_back();
    }

    auto list_it = m_lru_list.insert(m_lru_list.begin(), cache_key);
    m_template_plan_cache.emplace(cache_key, CacheEntry { plan, list_it, new_bytes });
    m_cache_total_bytes += new_bytes;
    return plan;
}

bool MaskedCcoeffMatcher::should_fallback_to_opencv(int mask_pixels, int result_positions)
{
    // 神秘调参值
    // - 极小 result + 低 K：稀疏路径整体工作量极小，留给 FFT/sparse
    // - 极小 result + 高 K（如 138×130/105×105）：K 超稀疏阈值，FFT 在小 DFT size 反而不如 OpenCV
    // - 中等 result 配中等 K：Windows 上 OpenCV 紧凑 SIMD 快；Android 上 OpenCV 慢约 300x，阈值大幅收紧

    if (result_positions < 1000 && mask_pixels < 2000) {
        return false;
    }

#ifdef __ANDROID__
    if (result_positions < 3000 && mask_pixels >= 500) {
        return true;
    }
    if (static_cast<long long>(mask_pixels) * result_positions < 8'000'000LL) {
        return true;
    }
#else
    if (result_positions < 12'000 && mask_pixels >= 500) {
        return true;
    }
    if (static_cast<long long>(mask_pixels) * result_positions < 25'000'000LL) {
        return true;
    }
#endif

    return false;
}

// 用 cv::dft 直接实现，消除冗余 FFT
//
// 当前 9 次 matchTemplate 的冗余：
//   FFT(I_c)  每通道算两次（分别用于 xcorr(T'_c, I_c) 和 xcorr(M, I_c)）
//   FFT(M)    每通道算两次（分别用于 xcorr(M, I_c) 和 xcorr(M, I_c²)）
//
// 优化后：
//   FFT(I_c) 和 FFT(I_c²) 每通道各算一次并复用
//   TemplatePlan（T'_c、稀疏列表）通过缓存跨调用复用
//
// 等价于 cv::matchTemplate(image, templ, result, TM_CCOEFF_NORMED, mask)
cv::Mat MaskedCcoeffMatcher::match(
    const cv::Mat& image_rgb,     // CV_8UC3
    const cv::Mat& templ_rgb,     // CV_8UC3
    const cv::Mat& mask_u8,       // CV_8UC1, 0 or 255
    const std::string& cache_key, // 模板侧 FFT 缓存键
    int mask_pixels)
{
    const int rh = image_rgb.rows - templ_rgb.rows + 1;
    const int rw = image_rgb.cols - templ_rgb.cols + 1;
    if (rh <= 0 || rw <= 0) {
        return {};
    }

    if (mask_pixels <= 0 || should_fallback_to_opencv(mask_pixels, rh * rw)) {
        return {};
    }

    const auto template_plan = get_or_build_template_plan(cache_key, templ_rgb, mask_u8, mask_pixels);
    if (!template_plan) {
        return {};
    }

    const double mask_area = template_plan->mask_area;
    const double sigma_T_sq = template_plan->sigma_T_sq;
    if (sigma_T_sq <= 1e-12) {
        return cv::Mat::zeros(rh, rw, CV_32F);
    }
    const double inv_mask_area = 1.0 / mask_area;
    // 图像块方差远低于模板方差或为均匀纯色区域时相关系数无定义，直接归零。
    // 8-bit 图像最小非零单通道方差为 (K-1)/K >= 0.5，variance_eps 远低于此，不影响真实匹配。
    const double variance_eps = std::max(sigma_T_sq * 1e-8, 1e-4);

    // 图像通道按 CV_8UC1 拆分：两条路径共用，避免提前整图扩成 CV_32F
    std::array<cv::Mat, 3> I_u8;
    cv::split(image_rgb, I_u8.data());

    // 稀疏直接相关（小模板快路径，比如基建任务中那种就很合适）
    // 双重条件：K < SPARSE_K_LIMIT 且总工作量 K×result_positions < SPARSE_WORK_LIMIT
    // 仅满足 K 小但结果矩阵极大时（如 49×28 模板/690×434 图）仍走 FFT 路径
    static constexpr int SPARSE_K_LIMIT = 2000;
    static constexpr long long SPARSE_WORK_LIMIT = 30'000'000LL;
    if (template_plan->K > 0 && template_plan->K < SPARSE_K_LIMIT &&
        static_cast<long long>(template_plan->K) * rh * rw < SPARSE_WORK_LIMIT) {
        // K < 2000 时，单通道和上限 2000*255=5.1e5，三通道平方和上限 2000*3*255²=3.9e8 < 2³²，
        // uint32_t 精确无损累加；按 8 行分块使 5 张工作表常驻 L1D，彻底消除 float->double 拓宽与中间 Mat 分配
        static constexpr int kTileH = 8;
        cv::Mat result(rh, rw, CV_32F);
        std::vector<float> num_tile(static_cast<size_t>(kTileH) * rw);
        std::vector<uint32_t> smir_tile(static_cast<size_t>(kTileH) * rw);
        std::vector<uint32_t> smig_tile(static_cast<size_t>(kTileH) * rw);
        std::vector<uint32_t> smib_tile(static_cast<size_t>(kTileH) * rw);
        std::vector<uint32_t> smi2_tile(static_cast<size_t>(kTileH) * rw);

        const double denom_eps = std::sqrt(sigma_T_sq) * 1e-5;
        const uint64_t K_u64 = static_cast<uint64_t>(template_plan->K);

        for (int y0 = 0; y0 < rh; y0 += kTileH) {
            const int th = std::min(kTileH, rh - y0);
            const size_t tile_elems = static_cast<size_t>(th) * rw;
            std::fill_n(num_tile.data(), tile_elems, 0.0f);
            std::fill_n(smir_tile.data(), tile_elems, 0u);
            std::fill_n(smig_tile.data(), tile_elems, 0u);
            std::fill_n(smib_tile.data(), tile_elems, 0u);
            std::fill_n(smi2_tile.data(), tile_elems, 0u);

            for (const auto& [dx, dy, T_prime] : template_plan->sparse_entries) {
                const float tp0 = T_prime[0];
                const float tp1 = T_prime[1];
                const float tp2 = T_prime[2];
                for (int ty = 0; ty < th; ++ty) {
                    const int sy = y0 + ty + dy;
                    const uint8_t* Ir = I_u8[0].ptr<uint8_t>(sy) + dx;
                    const uint8_t* Ig = I_u8[1].ptr<uint8_t>(sy) + dx;
                    const uint8_t* Ib = I_u8[2].ptr<uint8_t>(sy) + dx;
                    const size_t row_off = static_cast<size_t>(ty) * rw;
                    float* num_p = num_tile.data() + row_off;
                    uint32_t* smir_p = smir_tile.data() + row_off;
                    uint32_t* smig_p = smig_tile.data() + row_off;
                    uint32_t* smib_p = smib_tile.data() + row_off;
                    uint32_t* smi2_p = smi2_tile.data() + row_off;

                    for (int x = 0; x < rw; ++x) {
                        const uint32_t r = Ir[x];
                        const uint32_t g = Ig[x];
                        const uint32_t b = Ib[x];
                        num_p[x] +=
                            tp0 * static_cast<float>(r) + tp1 * static_cast<float>(g) + tp2 * static_cast<float>(b);
                        smir_p[x] += r;
                        smig_p[x] += g;
                        smib_p[x] += b;
                        smi2_p[x] += r * r + g * g + b * b;
                    }
                }
            }

            for (int ty = 0; ty < th; ++ty) {
                const size_t row_off = static_cast<size_t>(ty) * rw;
                const float* num_p = num_tile.data() + row_off;
                const uint32_t* smir_p = smir_tile.data() + row_off;
                const uint32_t* smig_p = smig_tile.data() + row_off;
                const uint32_t* smib_p = smib_tile.data() + row_off;
                const uint32_t* smi2_p = smi2_tile.data() + row_off;
                float* dst_p = result.ptr<float>(y0 + ty);

                for (int x = 0; x < rw; ++x) {
                    // K < 2000 时 K * smi2 <= 7.8e11 << 2^64，整数运算精确消除纯色块的浮点舍入残差
                    const uint64_t sr = smir_p[x];
                    const uint64_t sg = smig_p[x];
                    const uint64_t sb = smib_p[x];
                    const uint64_t sum_sq = sr * sr + sg * sg + sb * sb;
                    const uint64_t k_smi2 = K_u64 * static_cast<uint64_t>(smi2_p[x]);
                    if (k_smi2 <= sum_sq) {
                        dst_p[x] = 0.0f;
                        continue;
                    }
                    const double sigma_I_sq = static_cast<double>(k_smi2 - sum_sq) * inv_mask_area;
                    if (sigma_I_sq < variance_eps) {
                        dst_p[x] = 0.0f;
                        continue;
                    }
                    dst_p[x] = masked_ccoeff_detail::normalize_ccoeff(num_p[x], sigma_I_sq, sigma_T_sq, denom_eps);
                }
            }
        }
        return result;
    }

    // DFT 的填充尺寸：仅在确认走 FFT 路径后才需要
    // 实数输入使用 OpenCV 默认 CCS 紧致频谱（CV_64FC1，内存与 mulSpectrums 工作量均减半），
    // 并利用 IFFT 线性性在频域累加三通道分子，仅需 1 次分子 IFFT（节省 2 次 2D IFFT）
    const int dft_rows = cv::getOptimalDFTSize(image_rgb.rows + templ_rgb.rows - 1);
    const int dft_cols = cv::getOptimalDFTSize(image_rgb.cols + templ_rgb.cols - 1);

    cv::Mat padded(dft_rows, dft_cols, CV_64F, cv::Scalar(0));
    cv::Mat I_dft(dft_rows, dft_cols, CV_64F);
    cv::Mat spectrum(dft_rows, dft_cols, CV_64F);
    cv::Mat num_spectrum(dft_rows, dft_cols, CV_64F);
    cv::Mat result_buf(dft_rows, dft_cols, CV_64F);

    auto make_dft_into = [&](const cv::Mat& src, cv::Mat& out) {
        padded.setTo(0.0);
        src.convertTo(padded(cv::Rect(0, 0, src.cols, src.rows)), CV_64F);
        cv::dft(padded, out, 0);
    };

    std::array<cv::Mat, 3> T_prime_dft;
    cv::Mat M_dft(dft_rows, dft_cols, CV_64F);
    make_dft_into(template_plan->M, M_dft);
    for (int c = 0; c < 3; ++c) {
        T_prime_dft[c].create(dft_rows, dft_cols, CV_64F);
        make_dft_into(template_plan->T_prime[c], T_prime_dft[c]);
    }

    cv::Mat sigma_I_sq(rh, rw, CV_64F);

    // σ_I²(x,y) = M ⋆ (Σ_c I_c²) - (1/N) Σ_c (M ⋆ I_c)²
    padded.setTo(0.0);
    for (int y = 0; y < image_rgb.rows; ++y) {
        const uint8_t* r = I_u8[0].ptr<uint8_t>(y);
        const uint8_t* g = I_u8[1].ptr<uint8_t>(y);
        const uint8_t* b = I_u8[2].ptr<uint8_t>(y);
        double* dst = padded.ptr<double>(y);
        for (int x = 0; x < image_rgb.cols; ++x) {
            const int rv = r[x];
            const int gv = g[x];
            const int bv = b[x];
            dst[x] = static_cast<double>(rv * rv + gv * gv + bv * bv);
        }
    }
    cv::dft(padded, I_dft, 0);
    cv::mulSpectrums(I_dft, M_dft, spectrum, 0, true);
    cv::dft(spectrum, result_buf, cv::DFT_INVERSE | cv::DFT_SCALE);
    result_buf(cv::Rect(0, 0, rw, rh)).copyTo(sigma_I_sq);

    for (int c = 0; c < 3; ++c) {
        make_dft_into(I_u8[c], I_dft);

        // 频域累加 Σ_c DFT(I_c) * conj(DFT(T'_c))，循环外统一做一次 IFFT
        cv::mulSpectrums(I_dft, T_prime_dft[c], spectrum, 0, true);
        if (c == 0) {
            spectrum.copyTo(num_spectrum);
        }
        else {
            cv::add(num_spectrum, spectrum, num_spectrum);
        }

        // sigma_I² 第二项：-Σ_c (sum_MI_c)² / mask_area
        cv::mulSpectrums(I_dft, M_dft, spectrum, 0, true);
        cv::dft(spectrum, result_buf, cv::DFT_INVERSE | cv::DFT_SCALE);
        for (int y = 0; y < rh; ++y) {
            const double* mi = result_buf.ptr<double>(y);
            double* sig = sigma_I_sq.ptr<double>(y);
            for (int x = 0; x < rw; ++x) {
                sig[x] -= mi[x] * mi[x] * inv_mask_area;
            }
        }
    }

    // 分子单次 IFFT
    cv::dft(num_spectrum, result_buf, cv::DFT_INVERSE | cv::DFT_SCALE);

    const double denom_eps = std::sqrt(sigma_T_sq) * 1e-5;
    cv::Mat result_f32(rh, rw, CV_32F);
    for (int y = 0; y < rh; ++y) {
        const double* num_p = result_buf.ptr<double>(y);
        const double* sig_p = sigma_I_sq.ptr<double>(y);
        float* dst_p = result_f32.ptr<float>(y);
        for (int x = 0; x < rw; ++x) {
            const double s = sig_p[x];
            if (s < variance_eps) {
                dst_p[x] = 0.0f;
                continue;
            }
            dst_p[x] = masked_ccoeff_detail::normalize_ccoeff(num_p[x], s, sigma_T_sq, denom_eps);
        }
    }
    return result_f32;
}
}
