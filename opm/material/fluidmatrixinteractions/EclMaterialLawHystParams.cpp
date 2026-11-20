// -*- mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*-
// vi: set et ts=4 sw=4 sts=4:
/*
  Copyright 2022 Equinor ASA.

  This file is part of the Open Porous Media project (OPM).

  OPM is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  OPM is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with OPM.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <config.h>

#include <opm/material/fluidmatrixinteractions/EclMaterialLawHystParams.hpp>

#include <opm/material/fluidmatrixinteractions/EclEpsGridProperties.hpp>
#include <opm/material/fluidmatrixinteractions/EclMaterialLawManager.hpp>

#include <algorithm>
#include <cassert>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

namespace Opm::EclMaterialLaw {

/* constructors*/
template <class Traits>
HystParams<Traits>::
HystParams(typename Manager<Traits>::Params& params,
           const Manager<Traits>&            parent,
           const EclipseState&               eclState,
           const std::vector<unsigned>&      numericAquiferCells,
           const EclEpsGridProperties&       epsGridProperties,
           const EclEpsGridProperties*       epsImbGridProperties)
    : params_               { params }
    , parent_               { parent }
    , eclState_             { eclState }
    , numericAquiferCells_  { numericAquiferCells }
    , epsGridProperties_    { epsGridProperties }
    , epsImbGridProperties_ { epsImbGridProperties }
    , gasOilParams_         { std::make_shared<GasOilHystParams>() }
    , oilWaterParams_       { std::make_shared<OilWaterHystParams>() }
    , gasWaterParams_       { std::make_shared<GasWaterHystParams>() }
{}

/* public methods, alphabetically sorted */

template <class Traits>
void HystParams<Traits>::finalize()
{
    if (this->hasGasOil_()) {
        this->gasOilParams_->finalize();
    }

    if (this->hasOilWater_()) {
        this->oilWaterParams_->finalize();
    }

    if (this->hasGasWater_()) {
        this->gasWaterParams_->finalize();
    }
}

template <class Traits>
void HystParams<Traits>::setConfig(const unsigned satRegionIdx)
{
    if constexpr (Traits::enableHysteresis) {
        this->gasOilParams_->setConfig(this->parent_.hysteresisConfig());
        this->oilWaterParams_->setConfig(this->parent_.hysteresisConfig());
        this->gasWaterParams_->setConfig(this->parent_.hysteresisConfig());

        if (this->parent_.hysteresisConfig().enableWagHysteresis()) {
            this->gasOilParams_->setWagConfig(this->parent_.wagHystersisConfig(satRegionIdx));
            this->oilWaterParams_->setWagConfig(this->parent_.wagHystersisConfig(satRegionIdx));
            this->gasWaterParams_->setWagConfig(this->parent_.wagHystersisConfig(satRegionIdx));
        }
    }
}

template <class Traits>
void
HystParams<Traits>::
setDrainageParamsGasWater(const unsigned        elemIdx,
                          const unsigned        satRegionIdx,
                          const LookupFunction& lookupIdxOnLevelZeroAssigner)
{
    if (! this->hasGasWater_()) { return; }

    auto [gasWaterScaledInfo, gasWaterScaledPoints] = this->readScaledEpsPointsDrainage_
        (elemIdx, EclTwoPhaseSystemType::GasWater, lookupIdxOnLevelZeroAssigner);

    auto gasWaterDrainParams = typename TwoPhaseTypes<Traits>::GasWaterEpsParams{};

    gasWaterDrainParams.setConfig(this->parent_.gasWaterConfig());

    gasWaterDrainParams.setUnscaledPoints(this->params_.gasWaterUnscaledPointsVector[satRegionIdx]);
    gasWaterDrainParams.setScaledPoints(gasWaterScaledPoints);
    gasWaterDrainParams.setEffectiveLawParams(this->params_.gasWaterEffectiveParamVector[satRegionIdx]);

    gasWaterDrainParams.finalize();

    if constexpr (Traits::enableHysteresis) {
        this->gasWaterParams_->setDrainageParams
            (gasWaterDrainParams, gasWaterScaledInfo, EclTwoPhaseSystemType::GasWater);
    }
     else {
        *this->gasWaterParams_ = gasWaterDrainParams;
    }
}

template <class Traits>
void
HystParams<Traits>::
setDrainageParamsOilGas(const unsigned        elemIdx,
                        const unsigned        satRegionIdx,
                        const LookupFunction& lookupIdxOnLevelZeroAssigner)
{
    if (! this->hasGasOil_()) { return; }

    auto [gasOilScaledInfo, gasOilScaledPoints] = this->readScaledEpsPointsDrainage_
        (elemIdx, EclTwoPhaseSystemType::GasOil, lookupIdxOnLevelZeroAssigner);

    auto gasOilDrainParams = typename TwoPhaseTypes<Traits>::GasOilEpsParams{};

    gasOilDrainParams.setConfig(this->parent_.gasOilConfig());

    gasOilDrainParams.setUnscaledPoints(this->params_.gasOilUnscaledPointsVector[satRegionIdx]);
    gasOilDrainParams.setScaledPoints(gasOilScaledPoints);
    gasOilDrainParams.setEffectiveLawParams(this->params_.gasOilEffectiveParamVector[satRegionIdx]);

    gasOilDrainParams.finalize();

    if constexpr (Traits::enableHysteresis) {
        this->gasOilParams_->setDrainageParams
            (gasOilDrainParams, gasOilScaledInfo, EclTwoPhaseSystemType::GasOil);
    }
    else {
        *this->gasOilParams_ = gasOilDrainParams;
    }
}

template <class Traits>
void
HystParams<Traits>::
setDrainageParamsOilWater(const unsigned        elemIdx,
                          const unsigned        satRegionIdx,
                          const LookupFunction& lookupIdxOnLevelZeroAssigner)
{
    // We need to compute the oil-water scaled info even if we are running
    // a two-phase case without water (e.g. gas-oil). The reason is that the
    // oil-water scaled info is used when computing the initial condition see
    // e.g. equilibrationhelpers.cc and initstateequil.cc. Therefore, the
    // below 7 lines should not be put inside the if(hasOilWater_){} below.
    auto [oilWaterScaledInfo, oilWaterScaledPoints] = this->readScaledEpsPointsDrainage_
        (elemIdx, EclTwoPhaseSystemType::OilWater, lookupIdxOnLevelZeroAssigner);

    // TODO: This will reassign the same EclEpsScalingPointsInfo for each facedir
    //  since we currently does not support facedir for the scaling points info.
    //  When such support is added, we need to extend the below vector which has
    //  info for each cell to include three more vectors, one with info for each
    //  facedir of a cell
    this->params_.oilWaterScaledEpsInfoDrainage[elemIdx] = oilWaterScaledInfo;

    if (this->hasOilWater_()) {
        auto oilWaterDrainParams = typename TwoPhaseTypes<Traits>::OilWaterEpsParams{};

        oilWaterDrainParams.setConfig(this->parent_.oilWaterConfig());

        oilWaterDrainParams.setUnscaledPoints(this->params_.oilWaterUnscaledPointsVector[satRegionIdx]);
        oilWaterDrainParams.setScaledPoints(oilWaterScaledPoints);
        oilWaterDrainParams.setEffectiveLawParams(this->params_.oilWaterEffectiveParamVector[satRegionIdx]);

        oilWaterDrainParams.finalize();

        if constexpr (Traits::enableHysteresis) {
            this->oilWaterParams_->setDrainageParams
                (oilWaterDrainParams, oilWaterScaledInfo, EclTwoPhaseSystemType::OilWater);
        }
        else {
            *this->oilWaterParams_ = oilWaterDrainParams;
        }
    }
}

template <class Traits>
void
HystParams<Traits>::
setImbibitionParamsGasWater(const unsigned        elemIdx,
                            const unsigned        imbRegionIdx,
                            const LookupFunction& lookupIdxOnLevelZeroAssigner)
{
    if constexpr (Traits::enableHysteresis) {
        if (! this->hasGasWater_()) { return; }

        auto [gasWaterScaledInfo, gasWaterScaledPoints] = this->readScaledEpsPointsImbibition_
            (elemIdx, EclTwoPhaseSystemType::GasWater, lookupIdxOnLevelZeroAssigner);

        auto gasWaterImbParamsHyst = typename EclMaterialLaw::TwoPhaseTypes<Traits>::GasWaterEpsParams{};

        gasWaterImbParamsHyst.setConfig(this->parent_.gasWaterImbibitionConfig());

        gasWaterImbParamsHyst.setUnscaledPoints(this->params_.gasWaterUnscaledPointsVector[imbRegionIdx]);
        gasWaterImbParamsHyst.setScaledPoints(gasWaterScaledPoints);
        gasWaterImbParamsHyst.setEffectiveLawParams(this->params_.gasWaterEffectiveParamVector[imbRegionIdx]);

        gasWaterImbParamsHyst.finalize();

        this->gasWaterParams_->setImbibitionParams
            (gasWaterImbParamsHyst, gasWaterScaledInfo, EclTwoPhaseSystemType::GasWater);
    }
}

template <class Traits>
void
HystParams<Traits>::
setImbibitionParamsOilGas(const unsigned        elemIdx,
                          const unsigned        imbRegionIdx,
                          const LookupFunction& lookupIdxOnLevelZeroAssigner)
{
    if constexpr (Traits::enableHysteresis) {
        if (! this->hasGasOil_()) { return; }

        auto [gasOilScaledInfo, gasOilScaledPoints] = this->readScaledEpsPointsImbibition_
            (elemIdx, EclTwoPhaseSystemType::GasOil, lookupIdxOnLevelZeroAssigner);

        auto gasOilImbParamsHyst = typename TwoPhaseTypes<Traits>::GasOilEpsParams{};

        gasOilImbParamsHyst.setConfig(this->parent_.gasOilImbibitionConfig());

        gasOilImbParamsHyst.setUnscaledPoints(this->params_.gasOilUnscaledPointsVector[imbRegionIdx]);
        gasOilImbParamsHyst.setScaledPoints(gasOilScaledPoints);
        gasOilImbParamsHyst.setEffectiveLawParams(this->params_.gasOilEffectiveParamVector[imbRegionIdx]);

        gasOilImbParamsHyst.finalize();

        this->gasOilParams_->setImbibitionParams
            (gasOilImbParamsHyst, gasOilScaledInfo, EclTwoPhaseSystemType::GasOil);
    }
}

template <class Traits>
void
HystParams<Traits>::
setImbibitionParamsOilWater(const unsigned        elemIdx,
                            const unsigned        imbRegionIdx,
                            const LookupFunction& lookupIdxOnLevelZeroAssigner)
{
    if constexpr (Traits::enableHysteresis) {
        if (! this->hasOilWater_()) { return; }

        auto [oilWaterScaledInfo, oilWaterScaledPoints] = this->readScaledEpsPointsImbibition_
            (elemIdx, EclTwoPhaseSystemType::OilWater, lookupIdxOnLevelZeroAssigner);

        auto oilWaterImbParamsHyst = typename TwoPhaseTypes<Traits>::OilWaterEpsParams{};

        oilWaterImbParamsHyst.setConfig(this->parent_.oilWaterImbibitionConfig());

        oilWaterImbParamsHyst.setUnscaledPoints(this->params_.oilWaterUnscaledPointsVector[imbRegionIdx]);
        oilWaterImbParamsHyst.setScaledPoints(oilWaterScaledPoints);
        oilWaterImbParamsHyst.setEffectiveLawParams(this->params_.oilWaterEffectiveParamVector[imbRegionIdx]);

        oilWaterImbParamsHyst.finalize();

        this->oilWaterParams_->setImbibitionParams
            (oilWaterImbParamsHyst, oilWaterScaledInfo, EclTwoPhaseSystemType::OilWater);
    }
}

/* private methods, alphabetically sorted */

template <class Traits>
bool HystParams<Traits>::hasGasOil_() const
{
    return this->parent_.hasGas() && this->parent_.hasOil();
}

template <class Traits>
bool HystParams<Traits>::hasGasWater_() const
{
    return this->parent_.hasGas() && this->parent_.hasWater() && !this->parent_.hasOil();
}

template <class Traits>
bool HystParams<Traits>::hasOilWater_() const
{
    return this->parent_.hasOil() && this->parent_.hasWater();
}

template <class Traits>
std::pair<EclEpsScalingPointsInfo<typename Traits::Scalar>,
          EclEpsScalingPoints<typename Traits::Scalar>>
HystParams<Traits>::
readScaledEpsPoints_(const EclEpsGridProperties& epsGridProperties,
                     const unsigned              elemIdx,
                     const EclTwoPhaseSystemType type,
                     const LookupFunction&       fieldPropIdxOnLevelZero) const
{
    // For CpGrids with LGRs, field prop is inherited from parent/equivalent
    // cell from level 0.  LookupIdx is the index on level zero of the parent
    // cell or the equivalent cell of the leaf grid view cell with index 'elemIdx'.
    const auto lookupIdx = fieldPropIdxOnLevelZero(elemIdx);

    // Note: The lookupIdx coincides with elemIdx in the absence of LGRs.
    const unsigned satRegionIdx = epsGridProperties.satRegion(lookupIdx);

    auto result = std::pair<EclEpsScalingPointsInfo<Scalar>, EclEpsScalingPoints<Scalar>> {
        std::piecewise_construct,
        std::forward_as_tuple(this->parent_.unscaledEpsInfo(satRegionIdx)),
        std::forward_as_tuple()
    };

    const auto is_numaq_cell = std::ranges::binary_search
        (this->numericAquiferCells_, elemIdx);

    auto& [destInfo, destPoint] = result;

    destInfo.extractScaled(this->eclState_,
                           epsGridProperties,
                           lookupIdx,
                           is_numaq_cell);

    const EclEpsConfig& config = (type == EclTwoPhaseSystemType::OilWater)
         ? this->parent_.oilWaterConfig()
         : ((type == EclTwoPhaseSystemType::GasOil)
            ? this->parent_.gasOilConfig()
            : this->parent_.gasWaterConfig());

    destPoint.init(destInfo, config, type);

    return result;
}

template <class Traits>
std::pair<EclEpsScalingPointsInfo<typename Traits::Scalar>,
          EclEpsScalingPoints<typename Traits::Scalar>>
HystParams<Traits>::
readScaledEpsPointsDrainage_(const unsigned              elemIdx,
                             const EclTwoPhaseSystemType type,
                             const LookupFunction&       fieldPropIdxOnLevelZero) const
{
    return this->readScaledEpsPoints_(this->epsGridProperties_, elemIdx,
                                      type, fieldPropIdxOnLevelZero);
}

template <class Traits>
std::pair<EclEpsScalingPointsInfo<typename Traits::Scalar>,
          EclEpsScalingPoints<typename Traits::Scalar>>
HystParams<Traits>::
readScaledEpsPointsImbibition_(const unsigned              elemIdx,
                               const EclTwoPhaseSystemType type,
                               const LookupFunction&       fieldPropIdxOnLevelZero) const
{
    assert(this->epsImbGridProperties_ && "Imbibition grid properties must be initialized");

    return this->readScaledEpsPoints_(*this->epsImbGridProperties_, elemIdx,
                                      type, fieldPropIdxOnLevelZero);
}

// Make some actual code, by realizing the previously defined templated class
template class HystParams<ThreePhaseMaterialTraits<double,0,1,2,true,true>>;
template class HystParams<ThreePhaseMaterialTraits<float,0,1,2,true,true>>;

template class HystParams<ThreePhaseMaterialTraits<double,2,0,1,true,true>>;
template class HystParams<ThreePhaseMaterialTraits<float,2,0,1,true,true>>;

template class HystParams<ThreePhaseMaterialTraits<double,0,1,2,false,true>>;
template class HystParams<ThreePhaseMaterialTraits<float,0,1,2,false,true>>;

} // namespace Opm::EclMaterialLaw
